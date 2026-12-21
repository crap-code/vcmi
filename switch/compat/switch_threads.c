// Nintendo Switch: give threads a stack of a size the game expects.
//
// libnx creates a thread without an explicit stack size with 128 KiB
// (__syscall_thread_create). Every std::thread is created that way: the network
// thread, the in-process game server and the AI threads. On the platforms VCMI
// targets such threads get 1-8 MiB, and TBB workers, which run the AI elsewhere,
// 4 MiB. The link wraps pthread_create (-Wl,--wrap=pthread_create) so that a thread
// asking for less gets VCMI_SWITCH_THREAD_STACK_SIZE instead.
#include <pthread.h>
#include <stddef.h>

#define VCMI_SWITCH_THREAD_STACK_SIZE (4 * 1024 * 1024)

int __real_pthread_create(pthread_t * thread, const pthread_attr_t * attr, void * (*start)(void *), void * arg);

int __wrap_pthread_create(pthread_t * thread, const pthread_attr_t * attr, void * (*start)(void *), void * arg)
{
	size_t size = 0;
	if(attr && pthread_attr_getstacksize(attr, &size) == 0 && size >= VCMI_SWITCH_THREAD_STACK_SIZE)
		return __real_pthread_create(thread, attr, start, arg);

	pthread_attr_t sized;
	if(attr)
		sized = *attr;
	else
		pthread_attr_init(&sized);
	pthread_attr_setstacksize(&sized, VCMI_SWITCH_THREAD_STACK_SIZE);

	int result = __real_pthread_create(thread, &sized, start, arg);
	if(!attr)
		pthread_attr_destroy(&sized);
	return result;
}
