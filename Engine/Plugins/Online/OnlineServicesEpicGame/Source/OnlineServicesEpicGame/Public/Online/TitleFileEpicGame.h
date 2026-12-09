// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/TitleFileCommon.h"

#if defined(EOS_PLATFORM_BASE_FILE_NAME)
#include EOS_PLATFORM_BASE_FILE_NAME
#endif
#include "eos_titlestorage_types.h"

namespace UE::Online {

class FOnlineServicesEpicCommon;

struct FTitleFileEpicGameConfig
{
	FString SearchTag;
	int32 ReadChunkLengthBytes = 4096;
};

namespace Meta {

BEGIN_ONLINE_STRUCT_META(FTitleFileEpicGameConfig)
	ONLINE_STRUCT_FIELD(FTitleFileEpicGameConfig, SearchTag),
	ONLINE_STRUCT_FIELD(FTitleFileEpicGameConfig, ReadChunkLengthBytes)
END_ONLINE_STRUCT_META()

/* Meta */ }

class FTitleFileEpicGame : public FTitleFileCommon
{
public:
	using Super = FTitleFileCommon;

	ONLINESERVICESEPICGAME_API FTitleFileEpicGame(FOnlineServicesEpicCommon& InOwningSubsystem);
	virtual ~FTitleFileEpicGame() = default;

	// IOnlineComponent
	ONLINESERVICESEPICGAME_API virtual void Initialize() override;
	ONLINESERVICESEPICGAME_API virtual void UpdateConfig() override;

	// ITitleFile
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FTitleFileEnumerateFiles> EnumerateFiles(FTitleFileEnumerateFiles::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineResult<FTitleFileGetEnumeratedFiles> GetEnumeratedFiles(FTitleFileGetEnumeratedFiles::Params&& Params) override;
	ONLINESERVICESEPICGAME_API virtual TOnlineAsyncOpHandle<FTitleFileReadFile> ReadFile(FTitleFileReadFile::Params&& Params) override;

protected:
	EOS_HTitleStorage TitleStorageHandle = nullptr;

	FTitleFileEpicGameConfig Config;

	TOptional<TArray<FString>> EnumeratedFiles;

	static ONLINESERVICESEPICGAME_API EOS_TitleStorage_EReadResult EOS_CALL OnReadFileDataStatic(const EOS_TitleStorage_ReadFileDataCallbackInfo* Data);
	static ONLINESERVICESEPICGAME_API void EOS_CALL OnFileTransferProgressStatic(const EOS_TitleStorage_FileTransferProgressCallbackInfo* Data);
	static ONLINESERVICESEPICGAME_API void EOS_CALL OnReadFileCompleteStatic(const EOS_TitleStorage_ReadFileCallbackInfo* Data);
};

/* UE::Online */ }
