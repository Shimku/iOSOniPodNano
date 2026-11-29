/* What libsupc++ and G++'s code expect from a C library besides musl's:
 * the handle that marks this program for __cxa_atexit, and a terminate
 * handler that does not use newlib's stderr. Linked by tools/musl-c++. */
#include <stdlib.h>
#include <unistd.h>

void *__dso_handle = &__dso_handle;

void verbose_terminate(void) __asm__("_ZN9__gnu_cxx27__verbose_terminate_handlerEv");
void verbose_terminate(void)
{
	static const char m[] = "terminate called (uncaught C++ exception)\n";

	if (write(2, m, sizeof(m) - 1)) { }
	abort();
}
