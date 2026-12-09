// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NNERuntimeCoreMLHelper.h"

#include "CoreMinimal.h"
#include "HAL/Platform.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "NNERuntimeCoreMLLog.h"
#include "NNERuntimeCoreMLModelData.h"
#include "NNERuntimeCoreMLUtils.h"

#if UE_PLATFORM_MAC
#include "Mac/MacSystemIncludes.h"
#endif

#if defined(__APPLE__)
#import <Foundation/Foundation.h>
#import <CoreML/CoreML.h>

#include "Apple/ScopeAutoreleasePool.h"
#include "Apple/AppleStringUtils.h"
#endif // defined(__APPLE__)

namespace UE::NNERuntimeCoreML::Private
{
namespace Details
{

bool IsCompileDataValid(const FString& SentinelPath, const FString& CompiledModelPath, IPlatformFile& PlatformFile)
{
	class FModificationDateVisitor : public IPlatformFile::FDirectoryStatVisitor
	{
	public:
		FDateTime LatestModificationTime{};

		virtual bool Visit(const TCHAR* FilenameOrDirectory, const FFileStatData& StatData) override
		{
			if (StatData.ModificationTime > LatestModificationTime)
			{
				LatestModificationTime = StatData.ModificationTime;
			}
			return true;
		}
	};
	
	FFileStatData SentinelStat = PlatformFile.GetStatData(*SentinelPath);
	if (!SentinelStat.bIsValid)
	{
		return false;
	}
	FFileStatData CompileStat = PlatformFile.GetStatData(*CompiledModelPath);
	if (!CompileStat.bIsValid || SentinelStat.ModificationTime < CompileStat.ModificationTime)
	{
		return false;
	}
	FModificationDateVisitor Visitor{};
	if(!PlatformFile.IterateDirectoryStatRecursively(*CompiledModelPath, Visitor))
	{
		return false;
	}
	return SentinelStat.ModificationTime >= Visitor.LatestModificationTime;
}

bool DeleteDirectory(const FString& Directory, IPlatformFile& PlatformFile, FString* OutError = nullptr)
{
	SCOPED_NAMED_EVENT_TEXT("NNERuntimeCoreML::DeleteDirectory", FColor::Magenta);
	bool bSuccess = PlatformFile.DeleteDirectoryRecursively(*Directory);
	if (!bSuccess && OutError)
	{
		TCHAR Buffer[1024];
		FPlatformMisc::GetSystemErrorMessage(Buffer, UE_ARRAY_COUNT(Buffer), FPlatformMisc::GetLastError());
		*OutError = FString(Buffer);
	}
	return bSuccess;
}

#if defined(__APPLE__)
// Tries to move directory atomically. If target exists deletes source and returns true.
// Falls back to non atomic approach if the previous attempt failed and bAtomicOnly is false. 
// Tries to cleanup Source directory and potentially half moved Target directory on failure.
bool MoveDirectoryOrCleanup(
	const FString& Target,
	const FString& Source,
	bool bAtomicOnly,
	IPlatformFile& PlatformFile,
	FString& OutError)
{
	auto SourceANSI = StringCast<ANSICHAR>(*Source);
	auto TargetANSI = StringCast<ANSICHAR>(*Target);
	if (rename(SourceANSI.Get(), TargetANSI.Get()) == 0)
	{
		return true;
	}
	if (errno == ENOTEMPTY || errno == EEXIST)
	{
		// Directory already exists
		if (!DeleteDirectory(Source, PlatformFile, &OutError))
		{
			UE_LOGF(LogNNERuntimeCoreML, Warning, "Failed to delete source directory %ls: %ls", *Source, *OutError);
		}
		return true;
	}
	if (bAtomicOnly)
	{
		char ErrorMessage[256];
		if (strerror_r(errno, ErrorMessage, sizeof(ErrorMessage)) != 0)
		{
			ErrorMessage[0] = '\0';
		}
		DeleteDirectory(Source, PlatformFile);
		OutError = FString::Printf(TEXT("Failed to rename directory from %ls to %ls. Error: '%hs'"), *Source, *Target, ErrorMessage);
		return false;
	}
	// Fallback to copying directory file by file
	if (!DeleteDirectory(Target, PlatformFile, &OutError))
	{
		DeleteDirectory(Source, PlatformFile);
		OutError = FString::Printf(TEXT("Failed to delete target directory %ls: %ls"), *Target, *OutError);
		return false;
	}
	if (!PlatformFile.CopyDirectoryTree(*Target, *Source, /*bOverwriteAllExisting*/false))
	{
		DeleteDirectory(Source, PlatformFile);
		DeleteDirectory(Target, PlatformFile);
		OutError = FString::Printf(TEXT("Failed to copy directory from %ls to %ls."), *Source, *Target);
		return false;
	}
	if (!DeleteDirectory(Source, PlatformFile, &OutError))
	{
		UE_LOGF(LogNNERuntimeCoreML, Warning, "Failed to delete source directory %ls: %ls", *Source, *OutError);
	}
	return true;
}
#endif // defined(__APPLE__)
} // namespace Details

bool IsNPUAvailable()
{
#if defined(__APPLE__)
	SCOPED_AUTORELEASE_POOL;
	
	NSArray<id<MLComputeDeviceProtocol>>* Devices = MLAllComputeDevices();
	
	for(id<MLComputeDeviceProtocol> Device in Devices)
	{
		if ([Device isKindOfClass:[MLNeuralEngineComputeDevice class]]) {
			return true;
		}
	}
#endif // defined(__APPLE__)
	return false;
}

bool CompileModel(
	TConstArrayView64<uint8> FileData,
	const FGuid& FileId,
	EModelType ModelType,
	bool bCached,
	FString& OutCompiledModelPath,
	FString& OutError)
{
	SCOPED_NAMED_EVENT_F(TEXT("NNERuntimeCoreML::CompileModel%hs"), FColor::Magenta, (bCached ? "Cached" : "Uncached"));
	
#if defined(__APPLE__)
	using namespace Details;

	static FCriticalSection RootLock;
	static TMap<FGuid, TSharedPtr<FCriticalSection>> ModelLocks;

	static const FString CompilePathRoot = FPaths::Combine(FPlatformProcess::UserCachesDir(), TEXT("NNERuntimeCoreML"));
	const FString CompilePathBase = CompilePathRoot / FileId.ToString(EGuidFormats::DigitsWithHyphensLower);
	const FString CompilePath = CompilePathBase / TEXT("Model.mlmodelc");
	const FString SentinelPath = CompilePathBase / TEXT("Sentinel.complete");
	TSharedPtr<FCriticalSection> ModelLock;
	{
		FScopeLock Lock(&RootLock);
		TSharedPtr<FCriticalSection>* ModelLockPtr = ModelLocks.Find(FileId);
		if (ModelLockPtr)
		{
			ModelLock = *ModelLockPtr;
		}
		else
		{
			ModelLock = MakeShared<FCriticalSection>();
			ModelLocks.Add(FileId, ModelLock);
		}
	}
	{
		FScopeLock Lock(ModelLock.Get());
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		const bool CompilePathBaseExists = bCached && PlatformFile.DirectoryExists(*CompilePathBase);
		const bool CompileDataValid = CompilePathBaseExists && IsCompileDataValid(SentinelPath, CompilePath, PlatformFile);
		if (CompileDataValid)
		{
			OutCompiledModelPath = CompilePath;
		}
		else
		{
			// delete CompilePathBase if its data is corrupted
			if (CompilePathBaseExists && !CompileDataValid)
			{
				SCOPED_NAMED_EVENT_TEXT("NNERuntimeCoreML::CleanupCache", FColor::Magenta);
				UE_LOGF(LogNNERuntimeCoreML, Display, "Cached model at %ls is corrupted and needs to be recreated", *CompilePathBase);

#if UE_PLATFORM_MAC
				// On MacOS we might run multiple instances of our application. Therefore we use a system wide lock
				// to guarantee the invariant at the end of this block holds
				const FString DeleteLockName = FString::Printf(TEXT("NNERuntimeCoreML_%08X"), GetTypeHash(FileId));
				FSystemWideCriticalSection DeleteLock(DeleteLockName, FTimespan::FromSeconds(10));
				if (!DeleteLock.IsValid())
				{
					OutError = FString::Printf(TEXT("Failed to acquire system wide lock with name: %ls."), *DeleteLockName);
					return false;
				}
				if (IsCompileDataValid(SentinelPath, CompilePath, PlatformFile))
				{
					OutCompiledModelPath = CompilePath;
					return true;
				}
#endif
				if (!DeleteDirectory(CompilePathBase, PlatformFile, &OutError))
				{
					OutError = FString::Printf(TEXT("Failed to delete corrupted cache at %ls: %ls"), *CompilePathBase, *OutError);
					return false;
				}
			}
			// from now on CompilePathBase doesn't exist or it exists and the data is valid

			static const FString TempDirBase = FPaths::Combine(FPlatformProcess::UserTempDir(), TEXT("NNERuntimeCoreML"));
			const FString TempDir = TempDirBase / FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);

			const FString StagingPathBase = CompilePathRoot / (TEXT("Tmp_") + FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower));
			const FString StagingCompilePath = StagingPathBase / TEXT("Model.mlmodelc");
			const FString StagingSentinelPath = StagingPathBase / TEXT("Sentinel.complete");

			if (ModelType == EModelType::MLModelC)
			{
				const FString SaveDir = bCached ? StagingCompilePath : (TempDir + TEXT(".mlmodelc"));
				if (!SaveArrayToDirectory(FileData, SaveDir))
				{
					DeleteDirectory(bCached ? StagingPathBase : SaveDir, PlatformFile);
					OutError = FString::Printf(TEXT("Could not write model to disk at path %ls."), *SaveDir);
					return false;
				}
				OutCompiledModelPath = SaveDir;
				if (bCached)
				{
					if (!PlatformFile.OpenWrite(*StagingSentinelPath, IPlatformFile::EOpenWriteFlags::None).HasValue())
					{
						DeleteDirectory(StagingPathBase, PlatformFile);
						OutError = FString::Printf(TEXT("Failed to create sentinel file %ls."), *StagingSentinelPath);
						return false;
					}
					if (!MoveDirectoryOrCleanup(CompilePathBase, StagingPathBase, /*bAtomicOnly*/true, PlatformFile, OutError))
					{
						return false;
					}
					OutCompiledModelPath = CompilePath;
				}
			}
			else
			{
				FString ModelPath;
				// Save file data to temp directory
				if (ModelType == EModelType::MLModel)
				{
					ModelPath = TempDir / TEXT("CoreMLModel.mlmodel");
					if (!FFileHelper::SaveArrayToFile(FileData, *ModelPath))
					{
						DeleteDirectory(TempDir, PlatformFile);
						OutError = FString::Printf(TEXT("Could not write model to disk at path %ls."), *ModelPath);
						return false;
					}
				}
				else if (ModelType == EModelType::MLPackage)
				{
					ModelPath = TempDir / TEXT("CoreMLModel.mlpackage");
					if (!SaveArrayToDirectory(FileData, ModelPath))
					{
						DeleteDirectory(TempDir, PlatformFile);
						OutError = FString::Printf(TEXT("Could not write model to disk at path %ls."), *ModelPath);
						return false;
					}
				}
				else
				{
					OutError = FString::Printf(TEXT("Unexpected ModelType %i."), static_cast<int32>(ModelType));
					return false;
				}
				
				// Compile the model with CoreML and clean up temp directory
				NSURL* ModelURL = [NSURL fileURLWithPath:[NSString stringWithFString:ModelPath]];
				NSError* ErrorCompilationObj = nil;
				NSURL* CompiledModelURL;
				{
					SCOPED_NAMED_EVENT_TEXT("CoreML::compileModelAtURL", FColor::Magenta);
					CompiledModelURL = [MLModel compileModelAtURL:ModelURL error:&ErrorCompilationObj];
				} 
				if (!DeleteDirectory(TempDir, PlatformFile, &OutError))
				{
					UE_LOGF(LogNNERuntimeCoreML, Warning, "Failed to clean up model temp directory %ls: %ls", *TempDir, *OutError);
				}
				if (CompiledModelURL == nil)
				{
					OutError = [ErrorCompilationObj localizedDescription];
					return false;
				}
				
				const FString TmpCompilePath = FString{CompiledModelURL.path};
				OutCompiledModelPath = TmpCompilePath;
				if (bCached)
				{
					if (!PlatformFile.CreateDirectoryTree(*StagingPathBase))
					{
						DeleteDirectory(TmpCompilePath, PlatformFile);
						OutError = FString::Printf(TEXT("Failed to create directory %ls."), *StagingPathBase);
						return false;
					}
					if (!MoveDirectoryOrCleanup(StagingCompilePath, TmpCompilePath, /*bAtomicOnly*/false, PlatformFile, OutError))
					{
						DeleteDirectory(StagingPathBase, PlatformFile);
						return false;
					}
					if (!PlatformFile.OpenWrite(*StagingSentinelPath, IPlatformFile::EOpenWriteFlags::None).HasValue())
					{
						DeleteDirectory(StagingPathBase, PlatformFile);
						OutError = FString::Printf(TEXT("Failed to create sentinel file %ls."), *StagingSentinelPath);
						return false;
					}
					if (!MoveDirectoryOrCleanup(CompilePathBase, StagingPathBase, /*bAtomicOnly*/true, PlatformFile, OutError))
					{
						return false;
					}
					OutCompiledModelPath = CompilePath;
				}
			}
		}
	}
	return true;
#else // !defined(__APPLE__)
	OutError = TEXT("Compilation is only supported on Mac");
	return false;
#endif // defined(__APPLE__)
}

} // namespace UE::NNERuntimeCoreML::Private
