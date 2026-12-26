#include <stdlib.h>
#include <unistd.h>

// Changes directory before starting another program
int main(int argc, const char *argv[])
{
	if (argc < 2 || chdir(argv[1]) < 0)
		return 1;

	return system("echo started from another directory");
}
