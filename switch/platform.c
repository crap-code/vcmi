/*
 * platform.c, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <switch.h>
#include <unistd.h>

/// Exit to the HOME menu: oneTBB worker threads still run at exit, and the homebrew loader
/// crashes if it gets control back while thread stacks are mapped
u32 __nx_applet_exit_mode = 1;

/// Called by libnx before main()
void userAppInit(void)
{
	romfsInit();
	socketInitializeDefault();

	// SDL maps the buttons by position, map them by printed labels: only a, b, x and y differ from the SDL mapping
	setenv("SDL_GAMECONTROLLERCONFIG", "000038f853776974636820436f6e7400,Switch Controller,"
		"a:b0,b:b1,x:b2,y:b3,back:b11,start:b10,leftshoulder:b6,rightshoulder:b7,lefttrigger:b8,righttrigger:b9,"
		"leftstick:b4,rightstick:b5,dpup:b13,dpdown:b15,dpleft:b12,dpright:b14,leftx:a0,lefty:a1,rightx:a2,righty:a3,", 1);
}

/// Called by libnx after main()
void userAppExit(void)
{
	socketExit();
	romfsExit();
}

/// Missing in newlib, used by oneTBB
long sysconf(int name)
{
	switch(name)
	{
		case _SC_NPROCESSORS_ONLN:
		{
			u64 coreMask = 0;
			svcGetInfo(&coreMask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
			return __builtin_popcountll(coreMask);
		}
		case _SC_PAGESIZE:
			return 0x1000;
		default:
			errno = EINVAL;
			return -1;
	}
}

/// Missing in newlib, used by Boost.Asio
int pause(void)
{
	for(;;)
		svcSleepThread(1000000000);
}

int __real_pthread_create(pthread_t * thread, const pthread_attr_t * attr, void * (*start)(void *), void * arg);

/// std::thread cannot set the stack size, and the default one in libnx is only 128 KiB
int __wrap_pthread_create(pthread_t * thread, const pthread_attr_t * attr, void * (*start)(void *), void * arg)
{
	if(attr)
		return __real_pthread_create(thread, attr, start, arg);

	pthread_attr_t defaultAttr;
	pthread_attr_init(&defaultAttr);
	pthread_attr_setstacksize(&defaultAttr, 1024 * 1024);
	int result = __real_pthread_create(thread, &defaultAttr, start, arg);
	pthread_attr_destroy(&defaultAttr);
	return result;
}
