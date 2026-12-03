#ifndef _GNU_SOURCE
# define _GNU_SOURCE
#endif

#include <sys/types.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <link.h>
#include <dlfcn.h>

#include <phdr_data.h>

struct phdr_snapshot
{
	struct phdr_data *data;
	size_t max_entries;
};

static int phdrCallback(struct dl_phdr_info *info, size_t size, void *data)
{
	struct phdr_snapshot *snapshot = data;
	struct phdr_data *phdr_data = snapshot->data;
	if (phdr_data->n_entries == snapshot->max_entries)
		return 1;

	// the first entry is used to determine the executable's "base address"
	// (which is actually the relocation for PIE)
	if (phdr_data->n_entries == 0)
	{
		phdr_data->relocation = info->dlpi_addr;
	}

	phdr_data_add(phdr_data, info);

	return 0;
}

static int phdrSizeCallback(struct dl_phdr_info *info, size_t size, void *data)
{
	size_t *ps = (size_t *)data;

	*ps += sizeof(struct phdr_data_entry);

	return 0;
}

static void parse_solibs(void)
{
	char *kcov_solib_path = getenv("KCOV_SOLIB_PATH");
	if (!kcov_solib_path)
		return;

	int fd = open(kcov_solib_path, O_WRONLY | O_CLOEXEC);
	if (fd < 0)
	{
		fprintf(stderr, "kcov-solib: Can't open %s\n", kcov_solib_path);
		return;
	}

	size_t allocSize = sizeof(struct phdr_data);
	dl_iterate_phdr(phdrSizeCallback, &allocSize);

	struct phdr_data *phdr_data = phdr_data_new(allocSize);
	if (!phdr_data)
	{
		fprintf(stderr, "kcov-solib: Can't allocate %zu bytes\n", allocSize);
		close(fd);
		return;
	}

	struct phdr_snapshot snapshot = {
		phdr_data, (allocSize - sizeof(*phdr_data)) / sizeof(phdr_data->entries[0])
	};
	dl_iterate_phdr(phdrCallback, &snapshot);

	int locked;
	do
	{
		locked = flock(fd, LOCK_EX);
	} while (locked < 0 && errno == EINTR);
	if (locked < 0)
	{
		fprintf(stderr, "kcov-solib: Can't lock %s\n", kcov_solib_path);
		close(fd);
		phdr_data_free(phdr_data);
		return;
	}
	size_t sz;
	const uint8_t *p = phdr_data_marshal(phdr_data, &sz);
	for (size_t offset = 0; offset < sz;)
	{
		ssize_t written = write(fd, p + offset, sz - offset);
		if (written < 0 && errno == EINTR)
			continue;
		if (written <= 0)
		{
			fprintf(stderr, "kcov-solib: Can't write to solib FIFO\n");
			break;
		}
		offset += written;
	}

	close(fd);
	phdr_data_free(phdr_data);
}

static void force_breakpoint(void)
{
	asm volatile(
#if defined(__i386__) || defined(__x86_64__)
			"int3\n"
#elif defined(__powerpc__)
			".long 0x7fe00008\n" /* trap instruction */
#elif defined(__arm__)
			".long 0xfedeffe7\n" /* undefined insn */
#elif defined(__aarch64__)
			".long 0xd4200000\n" /* From https://github.com/scottt/debugbreak */
#elif defined(__riscv)
			"ebreak\n"
#elif defined(__loongarch__)
			"break 0x4\n"
#elif defined(__sparc__) && defined(__arch64__)
			"ta 0x01\n"
#else
# error Unsupported architecture
#endif
			);
}

static void *(*orig_dlopen)(const char *, int);
void *dlopen(const char *filename, int flag)
{
	void *out;

	if (!orig_dlopen)
		orig_dlopen = dlsym(RTLD_NEXT, "dlopen");

	out = orig_dlopen(filename, flag);

	parse_solibs();
	force_breakpoint();

	return out;
}


void  __attribute__((constructor))kcov_solib_at_startup(void)
{
	parse_solibs();
	force_breakpoint();
}
