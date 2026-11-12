/* host stub: GetVar from the environment */
#include <stdlib.h>
#include <string.h>
#define CONST_STRPTR const char *
#define STRPTR char *
static long GetVar(const char *name, char *buf, long size, long flags)
{
	const char *v = getenv(name);
	(void) flags;
	if (v == NULL)
		return -1;
	strncpy(buf, v, size - 1);
	buf[size - 1] = 0;
	return (long) strlen(buf);
}
