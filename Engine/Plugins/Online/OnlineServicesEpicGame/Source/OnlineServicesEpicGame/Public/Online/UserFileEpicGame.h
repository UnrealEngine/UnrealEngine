// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/UserFileCommon.h"

#if defined(EOS_PLATFORM_BASE_FILE_NAME)
#include EOS_PLATFORM_BASE_FILE_NAME
#endif
#include "eos_playerdatastorage_types.h"

namespace UE::Online {

class FOnlineServicesEpicCommon;

struct FUserFileEpicGameConfig
{
	int32 ChunkLengthBytes = 4096;
};

namespace Meta {

BEGIN_ONLINE_STRUCT_META(FUserFileEpicGameConfig)
	ONLINE_STRUCT_FIELD(FUserFileEpicGameConfig, ChunkLengthBytes)
END_ONLINE_STRUCT_META()

/* Meta */ }

class FUserFileEpicGame : public FUserFileCommon
{
public:
	using Super = FUserFileCommon;

	ONLINESERVICESEPICGAME_API FUserFileEpicGame(FOnlineServicesEpicCommon& InOwningSubsystem);
	virtual ~FUserFileEpicGame() = default;

	// IOnlineComponent
	ONLINESERVICESEPICGAME_API virtual void Initialize() override;
	ONLINESERVICESEPICGAME_API virtual void UpdateConfig() override;

	// IUserFile
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FUserFileEnumerateFiles> EnumerateFiles(FUserFileEnumerateFiles::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineResult<FUserFileGetEnumeratedFiles> GetEnumeratedFiles(FUserFileGetEnumeratedFiles::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FUserFileReadFile> ReadFile(FUserFileReadFile::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FUserFileWriteFile> WriteFile(FUserFileWriteFile::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FUserFileCopyFile> CopyFile(FUserFileCopyFile::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FUserFileDeleteFile> DeleteFile(FUserFileDeleteFile::Params&& Params) override;

protected:
	EOS_HPlayerDataStorage PlayerDataStorageHandle = nullptr;

	FUserFileEpicGameConfig Config;

	TMap<FAccountId, TArray<FString>> UserToFiles;

	static ONLINESERVICESEPICGAME_API EOS_PlayerDataStorage_EReadResult EOS_CALL OnReadFileDataStatic(const EOS_PlayerDataStorage_ReadFileDataCallbackInfo* Data);
	static ONLINESERVICESEPICGAME_API void EOS_CALL OnReadFileCompleteStatic(const EOS_PlayerDataStorage_ReadFileCallbackInfo* Data);

	static ONLINESERVICESEPICGAME_API EOS_PlayerDataStorage_EWriteResult EOS_CALL OnWriteFileDataStatic(const EOS_PlayerDataStorage_WriteFileDataCallbackInfo* Data, void* OutDataBuffer, uint32_t* OutDataWritten);
	static ONLINESERVICESEPICGAME_API void EOS_CALL OnWriteFileCompleteStatic(const EOS_PlayerDataStorage_WriteFileCallbackInfo* Data);

	static ONLINESERVICESEPICGAME_API void EOS_CALL OnFileTransferProgressStatic(const EOS_PlayerDataStorage_FileTransferProgressCallbackInfo* Data);
};

/* UE::Online */ }
