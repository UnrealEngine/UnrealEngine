// Copyright Epic Games, Inc. All Rights Reserved.

#include "P4LockdownService.h"
#include "CommandLine/CmdLineParameters.h"
#include "Logic/Services/Interfaces/ISTSourceControlService.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Logging/SubmitToolLog.h"
#include "SubmitToolCoreUtils.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Internationalization/Regex.h"
#include "Configuration/Configuration.h"
#include "Templates/UniquePtr.h"


FP4LockdownService::FP4LockdownService(const FP4LockdownParameters& InParameters, TWeakPtr<FSubmitToolServiceProvider> InServiceProvider)
	: ServiceProvider(InServiceProvider)
	, Parameters(InParameters)
{
	GetAdditionalHardlockedPaths();
	DownloadAllowListData();
}

void FP4LockdownService::DownloadAllowListData()
{
	if (Parameters.ConfigPaths.Num())
	{
		TArray<FString> DepotPaths;
		for (const TPair<FString, FString>& Pair : Parameters.ConfigPaths)
		{
			DepotPaths.Add(Pair.Value);
		}
		DownloadTask = ServiceProvider.Pin()->GetService<ISTSourceControlService>()->DownloadFiles(MoveTemp(DepotPaths), DownloadedFiles);
	}
}

bool FP4LockdownService::WaitForAllowListData()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FP4LockdownService::WaitForAllowListData);

	if (!DownloadTask.IsValid())
	{
		return false;
	}

	if (!DownloadTask.IsCompleted())
	{		
		UE_LOG(LogSubmitToolP4, Log, TEXT("Waiting for download of Stream Hardlock data..."));
		DownloadTask.Wait(FTimespan::FromSeconds(5));
		if (!DownloadTask.IsCompleted())
		{
			UE_LOG(LogSubmitToolP4, Warning, TEXT("Downloading config files from P4 timed out, hardlock status is not latest, will fallback to use cached files."));
			return false; 
		}
	}

	// Write the downloaded files to disk and return true if at least one file is written
	bool bSuccess = DownloadTask.IsCompleted() && DownloadTask.GetResult();
	if (bSuccess)
	{
		bSuccess = false;
		int32 I = 0;
		for (const TPair<FString, FString>& Pair : Parameters.ConfigPaths)
		{
			if (DownloadedFiles.Contains(Pair.Value))
			{
				FSharedBuffer FileBuffer = DownloadedFiles[Pair.Value];
				const FString Path = GetFilePath(Pair.Key);
				if (TUniquePtr<FArchive> File{ IFileManager::Get().CreateFileWriter(*Path, FILEWRITE_EvenIfReadOnly) })
				{
					File->Serialize(const_cast<void*>(FileBuffer.GetData()), FileBuffer.GetSize());
					bSuccess = true;
				}
				else
				{
					UE_LOG(LogSubmitToolP4, Warning, TEXT("Couldn't create lockdown file %s"), *Path)
				}
			}
		}
	}
	else
	{
		UE_LOG(LogSubmitToolP4, Warning, TEXT("Downloading config files from P4 failed, hardlock status is not latest, will fallback to use cached files."));
	}
	DownloadTask = {};
	return bSuccess;
}

FPathLockdownResult FP4LockdownService::ArePathsInLockdown(const TArray<FSCFileRef>& InPaths)
{	
	TRACE_CPUPROFILER_EVENT_SCOPE(FP4LockdownService::ArePathsInLockdown);

	FPathLockdownResult GlobalResult{ TSet<FString>(), TSet<FString>(), false, true };

	if (InPaths.IsEmpty())
	{
		UE_LOG(LogSubmitToolP4, Warning, TEXT("No files to check for lockdown"));
		return GlobalResult;
	}

	// Only allow one thread at a time to check ArePathsInLockdown
	FScopeLock Scope(&Mutex);

	// Wait for download
	bool bShouldParseDownloadedData = (AllowListState < EAllowListState::Downloaded) ? WaitForAllowListData() : false;
	
	// Parse new allow list data
	if (AllowListState == EAllowListState::Missing || bShouldParseDownloadedData)
	{
		ParseAllowListData();
		AllowListState = bShouldParseDownloadedData ? EAllowListState::Downloaded : EAllowListState::Cached;
	}

	// Finally validate the paths
	for(const FSCFileRef& Path : InPaths)
	{
		FPathLockdownResult Result = IsPathInLockdown(Path->GetDepotPath());

		if(Result.bIsLocked)
		{
			UE_LOG(LogSubmitToolP4Debug, Warning, TEXT("File %s is locked down by %s.\n%s"), *Path->GetDepotPath(), *FSubmitToolCoreUtils::StringBuilderJoin<64>(Result.GroupNames, TEXT(", ")), *FSubmitToolCoreUtils::StringBuilderJoin(Result.Messages, TEXT("\n")));
			GlobalResult.bAllowlisted &= Result.bAllowlisted;
			GlobalResult.bIsLocked = Result.bIsLocked;

			GlobalResult.GroupNames.Append(MoveTemp(Result.GroupNames));
			GlobalResult.Messages.Append(MoveTemp(Result.Messages));
		}
	}

	return GlobalResult;
}

FPathLockdownResult FP4LockdownService::IsPathInLockdown(const FString& InPath) const
{
	FString PerforceUserName;
	FCmdLineParameters::Get().GetValue(FSubmitToolCmdLine::P4User, PerforceUserName);

	FPathLockdownResult bOverallLockdownResult { TSet<FString>(), TSet<FString>(), false, true};

	for(const FAllowListData& data : AllowListData)
	{
		bool bIsLocked = false;

		auto EvaluateViews = [&bIsLocked, &InPath](const TArray<TPair<bool, FString>>& Views)
		{
			for (const TPair<bool, FString>& View : Views)
			{
				if (bIsLocked != View.Key)
				{
					FRegexPattern Pattern = FRegexPattern(View.Value, ERegexPatternFlags::CaseInsensitive);
					FRegexMatcher regex = FRegexMatcher(MoveTemp(Pattern), InPath);

					if (regex.FindNext())
					{
						bIsLocked = View.Key;
					}
				}
			}
		};
		EvaluateViews(data.Views);

		bool bIsInOverrideAllowlist = false;
		for (const FOverrideData& Override : OverrideData)
		{
			if (Override.Sections.Contains(data.GroupName) && Override.AllowListers.Contains(PerforceUserName))
			{
				EvaluateViews(Override.Views);
				bIsInOverrideAllowlist = true;
			}
		}

		if (bIsLocked)
		{
			const bool bAllowlisted = bIsInOverrideAllowlist || data.AllowListers.Contains(PerforceUserName);
			const FString Message = bAllowlisted ? FString::Printf(TEXT("[Allowlisted] %s"), *data.Message) : data.Message;
			bOverallLockdownResult.GroupNames.Add(data.GroupName);
			bOverallLockdownResult.Messages.Add(Message);
			bOverallLockdownResult.bIsLocked = true;
			bOverallLockdownResult.bAllowlisted &= bAllowlisted;
		}
	}

	for(const FString& AdditionalHardlockedPath : AdditionalHardlocks)
	{
		FRegexPattern Pattern = FRegexPattern(AdditionalHardlockedPath, ERegexPatternFlags::CaseInsensitive);
		FRegexMatcher regex = FRegexMatcher(MoveTemp(Pattern), InPath);

		if(regex.FindNext())
		{
			bOverallLockdownResult.bIsLocked = true;
			bOverallLockdownResult.bAllowlisted = false;
			break;
		}
	}

	return bOverallLockdownResult;
}

void RegexEscapeInline(FString& InOutRegex)
{
	for (int i = InOutRegex.Len() - 1; i >= 0; --i)
	{
		switch (InOutRegex[i])
		{
			case TEXT('\\'):
			case TEXT('*'):
			case TEXT('+'):
			case TEXT('?'):
			case TEXT('|'):
			case TEXT('{'):
			case TEXT('}'):
			case TEXT('['):
			case TEXT(']'):
			case TEXT('('):
			case TEXT(')'):
			case TEXT('^'):
			case TEXT('$'):
			case TEXT('.'):
			case TEXT('#'):
			case TEXT(' '):
				InOutRegex.InsertAt(i, TEXT('\\'));
				break;
		}
	}
}

void FP4LockdownService::GetAdditionalHardlockedPaths()
{
	AdditionalHardlocks.Reserve(Parameters.AdditionalHardlockedPaths.Num());
	for (FString EscapedViewLine : Parameters.AdditionalHardlockedPaths)
	{
		RegexEscapeInline(EscapedViewLine);
		EscapedViewLine.ReplaceInline(TEXT("\\*"), TEXT("[^/]*"));
		EscapedViewLine.ReplaceInline(TEXT("\\.\\.\\."), TEXT(".*"));

		AdditionalHardlocks.Add(MoveTemp(EscapedViewLine));
	}
}

void FP4LockdownService::ParseAllowListData()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FP4LockdownService::ParseAllowListData);
	AllowListData.Reset();
	OverrideData.Reset();

	for(const TPair<FString, FString>& Config : Parameters.ConfigPaths)
	{
		FString Filepath = GetFilePath(Config.Key);
		if(IFileManager::Get().FileExists(*Filepath))
		{
			FConfigFile LockdownConfig;
			LockdownConfig.bPythonConfigParserMode = true;
			LockdownConfig.Read(Filepath);

			for (const TPair<FString, FConfigSection>& ConfigPair : AsConst(LockdownConfig))
			{
				const FConfigSection& ConfigSection = ConfigPair.Value;
				
				const FConfigValue* AllowList = ConfigSection.Find(TEXT("allowlist"));
				if (AllowList == nullptr)
				{
					continue;
				}

				const FConfigValue* Status = ConfigSection.Find(TEXT("status"));
				if (Status == nullptr)
				{
					continue;
				}

				FAllowListData* data;
				if (Status->GetSavedValue() == TEXT("hardcore"))
				{
					data = &AllowListData.AddDefaulted_GetRef();
				}
				else if (Status->GetSavedValue() == TEXT("override"))
				{
					const FConfigValue* SectionList = ConfigSection.Find(TEXT("sectionlist"));
					if (SectionList == nullptr)
					{
						continue;
					}

					FOverrideData& Override = OverrideData.AddDefaulted_GetRef();
					data = &Override;

					TArray<FString> Sections;
					SectionList->GetSavedValue().ParseIntoArray(Sections, TEXT(","), true);

					for(FString& Section : Sections)
					{
						Section.ToLowerInline();
						Override.Sections.Add(MoveTemp(Section));
					}
				}
				else
				{
					continue;
				}

				data->GroupName = ConfigPair.Key;

				const FConfigValue* Message = ConfigSection.Find(TEXT("message"));
				if (Message != nullptr)
				{
					data->Message = Message->GetSavedValue();
				}

				TArray<FString> Allowlisters;
				AllowList->GetSavedValue().ParseIntoArray(Allowlisters, TEXT(","), true);

				for(FString& AllowLister : Allowlisters)
				{
					AllowLister.ToLowerInline();
					data->AllowListers.Add(MoveTemp(AllowLister));
				}

				TArray<FString> View;
				ConfigSection.MultiFind(TEXT("view"), View, true);
				for(FString& ViewLine : View)
				{
					if(ViewLine.IsEmpty())
					{
						continue;
					}

					bool bIsLocked = true;
					if(ViewLine.StartsWith(TEXT("-"), ESearchCase::CaseSensitive))
					{
						bIsLocked = false;
						ViewLine.MidInline(1);
					}

					RegexEscapeInline(ViewLine);
					ViewLine.ReplaceInline(TEXT("\\*"), TEXT("[^/]*"), ESearchCase::CaseSensitive);
					ViewLine.ReplaceInline(TEXT("\\.\\.\\."), TEXT(".*"), ESearchCase::CaseSensitive);

					data->Views.Add(TPair<bool, FString>(bIsLocked, MoveTemp(ViewLine)));
				}
			}
		}
		else
		{
			UE_LOG(LogSubmitToolP4Debug, Error, TEXT("File %s doesn't exist"), *Filepath);
		}
	}
}

FString FP4LockdownService::GetFilePath(const FString& InConfigId)
{
	FString EngineDir = FPaths::ConvertRelativePathToFull(FPaths::EngineDir());
	FPaths::NormalizeDirectoryName(EngineDir);
	
	const FGuid guid = FGuid::NewGuid();
	FString LocalFilePath = EngineDir + TEXT("/Intermediate/SubmitTool/P4Lockdown/") + InConfigId + TEXT(".ini");
	LocalFilePath = FPaths::ConvertRelativePathToFull(LocalFilePath);
	FPaths::NormalizeFilename(LocalFilePath);
		
	return LocalFilePath;
}
