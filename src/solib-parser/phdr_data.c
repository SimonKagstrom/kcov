#ifndef _GNU_SOURCE
# define _GNU_SOURCE
#endif
#include "phdr_data.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <link.h>

#define KCOV_MAGIC         0x6b636f76 /* "kcov" */
#define KCOV_SOLIB_VERSION 3
#define KCOV_SOLIB_MAX_SIZE (4 * 1024 * 1024)

// Add symbols missing from FreeBSD's elfutils
#ifndef __ELF_NATIVE_CLASS
#ifdef __LP64__
#define __ELF_NATIVE_CLASS 64
#else
#define __ELF_NATIVE_CLASS 32
#endif
#endif
#ifndef ElfW
// Copied from glibc's elf/link.h
#define ElfW(type)	_ElfW (Elf, __ELF_NATIVE_CLASS, type)
#define _ElfW(e,w,t)	_ElfW_1 (e, w, _##t)
#define _ElfW_1(e,w,t) e##w##t
#endif

struct phdr_data *phdr_data_new(size_t allocSize)
{
	if (allocSize < sizeof(struct phdr_data) || allocSize > KCOV_SOLIB_MAX_SIZE)
		return NULL;
	struct phdr_data *p = malloc(allocSize);
	if (!p)
		return NULL;

	memset(p, 0, sizeof(*p));
	p->magic = KCOV_MAGIC;
	p->version = KCOV_SOLIB_VERSION;

	return p;
}

void phdr_data_free(struct phdr_data *p)
{
	free(p);
}


void phdr_data_add(struct phdr_data *p, struct dl_phdr_info *info)
{
	uint32_t n = p->n_entries + 1;
	uint32_t curEntry = p->n_entries;
	int phdr;

	struct phdr_data_entry *cur = &p->entries[curEntry];

	memset(cur, 0, sizeof(*cur));
	strncpy(cur->name, info->dlpi_name, sizeof(cur->name) - 1);

	cur->n_segments = 0;
	for (phdr = 0; phdr < info->dlpi_phnum; phdr++)
	{
		const ElfW(Phdr) *curHdr = &info->dlpi_phdr[phdr];
		struct phdr_data_segment *seg = &cur->segments[cur->n_segments];

		if (curHdr->p_type != PT_LOAD)
			continue;

		if (cur->n_segments >= sizeof(cur->segments) / sizeof(cur->segments[0]))
		{
			fprintf(stderr, "Too many segments\n");
			return;
		}

		seg->paddr = curHdr->p_paddr;
		seg->vaddr = info->dlpi_addr + curHdr->p_vaddr;
		seg->size = curHdr->p_memsz;

		cur->n_segments++;
	}

	p->n_entries = n;
}

void *phdr_data_marshal(struct phdr_data *p, size_t *out_sz)
{
	*out_sz = sizeof(struct phdr_data) + sizeof(struct phdr_data_entry) * p->n_entries;

	return (void *)p;
}

size_t phdr_data_frame_size(const struct phdr_data *p)
{
	if (p->magic != KCOV_MAGIC || p->version != KCOV_SOLIB_VERSION)
		return 0;
	if (p->n_entries > (KCOV_SOLIB_MAX_SIZE - sizeof(*p)) / sizeof(p->entries[0]))
		return 0;

	return sizeof(*p) + p->n_entries * sizeof(p->entries[0]);
}

struct phdr_data *phdr_data_unmarshal(void *p, size_t size)
{
	struct phdr_data *out = (struct phdr_data *)p;
	if (size < sizeof(*out))
		return NULL;

	size_t frame_size = phdr_data_frame_size(out);
	if (!frame_size || frame_size != size)
		return NULL;

	for (uint32_t i = 0; i < out->n_entries; i++)
	{
		struct phdr_data_entry *entry = &out->entries[i];
		if (!memchr(entry->name, '\0', sizeof(entry->name)) ||
				entry->n_segments > sizeof(entry->segments) / sizeof(entry->segments[0]))
			return NULL;
	}

	return out;
}
