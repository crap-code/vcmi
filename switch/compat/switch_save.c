// Nintendo Switch: keep VCMI's writable user data (config, saves, mods) in the title's
// own save data when running as an installed title (NSP), so nothing has to be copied to
// the SD card. The NACP requires a user at launch, so each Switch user gets their own
// account save data; device save data is the fallback when no user was preselected.
// As an NRO the SD card layout is kept.
#include <switch.h>
#include <stdbool.h>
#include <stdlib.h>

#include "switch_save.h"

// Created here on first start; the NACP declares no save data.
#define VCMI_SAVE_SIZE    0x10000000ULL // 256 MiB
#define VCMI_SAVE_JOURNAL 0x08000000ULL // 128 MiB: the most that can be written between commits

static bool g_mounted;

static void vcmiSwitchSaveExit(void)
{
	if (!g_mounted)
		return;
	fsdevCommitDevice(VCMI_SWITCH_SAVE_DEVICE);
	fsdevUnmountDevice(VCMI_SWITCH_SAVE_DEVICE);
	g_mounted = false;
}

bool vcmiSwitchSaveMount(void)
{
	if (g_mounted)
		return true;

	// Only as an installed title. An NRO (hbmenu, or title takeover under a game) runs
	// with another title's program id, whose save data must not be touched.
	if (!envIsNso())
		return false;

	u64 programId = 0;
	if (R_FAILED(svcGetInfo(&programId, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0)) || programId == 0)
		return false;

	// The user picked in the system's user selector at launch.
	AccountUid uid = {0};
	bool haveUser = false;
	if (R_SUCCEEDED(accountInitialize(AccountServiceType_Application)))
	{
		haveUser = R_SUCCEEDED(accountGetPreselectedUser(&uid)) && accountUidIsValid(&uid);
		accountExit();
	}

	FsFileSystem fs;
	Result rc = haveUser ? fsOpen_SaveData(&fs, programId, uid) : fsOpen_DeviceSaveData(&fs, programId);
	if (R_FAILED(rc))
	{
		// First launch (for this user): create the save data.
		FsSaveDataAttribute attr = {0};
		attr.application_id = programId;
		if (haveUser)
		{
			attr.uid = uid;
			attr.save_data_type = FsSaveDataType_Account;
		}
		else
			attr.save_data_type = FsSaveDataType_Device;

		FsSaveDataCreationInfo info = {0};
		info.save_data_size = VCMI_SAVE_SIZE;
		info.journal_size = VCMI_SAVE_JOURNAL;
		info.available_size = 0x4000;
		info.owner_id = programId;
		info.save_data_space_id = FsSaveDataSpaceId_User;

		FsSaveDataMetaInfo meta = {0};
		if (R_SUCCEEDED(fsCreateSaveDataFileSystem(&attr, &info, &meta)))
			rc = haveUser ? fsOpen_SaveData(&fs, programId, uid) : fsOpen_DeviceSaveData(&fs, programId);
	}
	if (R_FAILED(rc))
		return false;

	if (fsdevMountDevice(VCMI_SWITCH_SAVE_DEVICE, fs) == -1)
	{
		fsFsClose(&fs);
		return false;
	}

	g_mounted = true;
	atexit(vcmiSwitchSaveExit);
	return true;
}

void vcmiSwitchSaveCommit(void)
{
	// Fails harmlessly while a file is still open for writing; the next commit
	// (or the one at exit) picks the change up.
	if (g_mounted)
		fsdevCommitDevice(VCMI_SWITCH_SAVE_DEVICE);
}
