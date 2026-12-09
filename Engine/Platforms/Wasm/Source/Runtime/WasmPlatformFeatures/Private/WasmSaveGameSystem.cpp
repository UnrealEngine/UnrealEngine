// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WasmSaveGameSystem.h"
#include "GameDelegates.h"
#include "WasmJavaScriptFx.h"

DEFINE_LOG_CATEGORY_STATIC(LogWasmSaveGame, Log, All);

//
// Implementation members
//

FWasmSaveGameSystem::FWasmSaveGameSystem()
{
	Initialize();
}

FWasmSaveGameSystem::~FWasmSaveGameSystem()
{
	Shutdown();
}

void FWasmSaveGameSystem::Initialize()
{
	EM_ASM(console.log("FWasmSaveGameSystem::Initialize"));
// move this to WasmPlatformFile.cpp
//	EM_ASM(
//		FS.mkdir('/persistent');
//		FS.mount(IDBFS, {}, '/persistent');
//		FS.syncfs(true, function (err) {
//			// handle callback
//		});
//	);
}

void FWasmSaveGameSystem::Shutdown()
{
	EM_ASM(console.log("FWasmSaveGameSystem::Shutdown"));
// move this to WasmPlatformFile.cpp
//		EM_ASM(
//			FS.syncfs(function (err) {
//				// handle callback
//			});
//		);
}

ISaveGameSystem::ESaveExistsResult FWasmSaveGameSystem::DoesSaveGameExistWithResult(const TCHAR* Name, const int32 UserIndex)
{
	return UE_DoesSaveGameExist(TCHAR_TO_ANSI(*GetSaveGamePath(Name, UserIndex))) ? ESaveExistsResult::OK : ESaveExistsResult::DoesNotExist;
}

bool FWasmSaveGameSystem::SaveGame(bool bAttemptToUseUI, const TCHAR* Name, const int32 UserIndex, const TArray<uint8>& Data)
{
	return UE_SaveGame(TCHAR_TO_ANSI(*GetSaveGamePath(Name,UserIndex)),(char*)Data.GetData(),Data.Num());
}

bool FWasmSaveGameSystem::LoadGame(bool bAttemptToUseUI, const TCHAR* Name, const int32 UserIndex, TArray<uint8>& Data)
{
	char*	OutData;
	int		Size;
	bool Result = UE_LoadGame(TCHAR_TO_ANSI(*GetSaveGamePath(Name,UserIndex)),&OutData,&Size);
	if (!Result)
		return false;
	Data.Append((uint8*)OutData,Size);
	::free (OutData);
	return true;
}

bool FWasmSaveGameSystem::DeleteGame(bool bAttemptToUseUI, const TCHAR* Name, const int32 UserIndex)
{
	return UE_DeleteSavedGame(TCHAR_TO_ANSI(*GetSaveGamePath(Name,UserIndex)));
}

FString FWasmSaveGameSystem::GetSaveGamePath(const TCHAR* Name, const int32 UserIndex)
{
	return FString::Printf(TEXT("%s""SaveGames/%s%d.sav"), *FPaths::ProjectSavedDir(), Name, UserIndex);
}
