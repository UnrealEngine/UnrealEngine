// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CrashDiagnosticsModule.h"

#include "CrashDescription.h"
#include "CrashDiagnosticsLog.h"
#include "CrashDiagnosticsMenus.h"
#include "CrashDiagnosticsSettings.h"
#include "CrashKnownIssuesManager.h"
#include "Editor.h"
#include "PlatformErrorReport.h"
#include "SEditorCrashesPanel.h"
#include "TedsEditorCrashDataStorageFactory.h"
#include "ToolMenus.h"
#include "Analytics/CrashReportsPrivacySettings.h"
#include "Columns/TedsCrashColumns.h"
#include "Diagnostics/EditorDiagnosticsColumns.h"
#include "DataStorage/Features.h"
#include "Editor/EditorPerformanceSettings.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericPlatformCrashContext.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Widgets/Images/SLayeredImage.h"

#define LOCTEXT_NAMESPACE "FCrashDiagnosticsModule"

DEFINE_LOG_CATEGORY(LogCrashDiagnostics);

namespace UE::Editor::CrashDiagnostics::Private
{
	static FAutoConsoleCommand AddCrashesToDataStorageCommand
		(
			TEXT("Editor.CrashDiagnostics.AddCrashesToDataStorage"),
			TEXT("Clear all existing crash rows and reload them from the Saved/Crashes folder into the Data Storage"),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				using namespace UE::Editor::DataStorage;
				if (ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
				{
					if (FCrashDiagnosticsModule* Module = FCrashDiagnosticsModule::Get())
					{
						DataStorage->RemoveAllRowsWith<FEditorCrashGUIDColumn>();
						GConfig->LoadFile(UCrashDiagnosticsSettings::StaticClass()->GetConfigName());
						Module->LoadCrashDiagnosticsSettings(); // Forces a reset of PreviousSessionStartTime, useful for testing
						Module->AddCrashesToDataStorage(*DataStorage);
					}
				}
			})
		);

	/** Return true if a user can see the notifications of this editor session */
	static bool IsInteractiveSession()
	{
		return !FApp::IsUnattended()
			&& FSlateApplication::IsInitialized()
			&& !UE::IsRunningUnattendedScript()
			&& !GIsAutomationTesting
			&& !IsRunningCommandlet()
			&& !GIsBuildMachine;
	}
}


namespace UE::Editor::CrashDiagnostics
{

void FCrashDiagnosticsModule::StartupModule()
{
	using namespace UE::Editor::DataStorage;

	KnownIssuesManager = MakeUnique<FCrashKnownIssuesManager>();

	FEditorDelegates::OnEditorInitialized.AddRaw(this, &FCrashDiagnosticsModule::OnEditorInitialized);

	MenuStartupCallbackHandle = UToolMenus::RegisterStartupCallback(
		FSimpleMulticastDelegate::FDelegate::CreateStatic(&FCrashDiagnosticsMenus::RegisterMenus));
}

void FCrashDiagnosticsModule::ShutdownModule()
{
	FEditorDelegates::OnEditorInitialized.RemoveAll(this);

	if (MenuStartupCallbackHandle.IsValid())
	{
		UToolMenus::UnRegisterStartupCallback(MenuStartupCallbackHandle);
	}

	FCrashDiagnosticsMenus::UnregisterMenus();
}

TArray<TSharedRef<FPrimaryCrashProperties>> FCrashDiagnosticsModule::RetrieveSavedCrashes()
{
	TArray<TSharedRef<FPrimaryCrashProperties>> Crashes;

	const FString CrashFolder = FPaths::Combine(*FPaths::ProjectSavedDir(), TEXT("Crashes"));
	if (!FPaths::DirectoryExists(CrashFolder))
	{
		return Crashes;
	}

	IFileManager::Get().IterateDirectory(*CrashFolder,
		[&Crashes](const TCHAR* FilenameOrDirectory, bool bIsDirectory)
		{
			if (bIsDirectory)
			{
				const FPlatformErrorReport ErrorReport(FilenameOrDirectory);
				FString Filename;
				// CrashContext.runtime-xml has the precedence over the WER
				if (ErrorReport.FindFirstReportFileWithExtension(Filename, FGenericCrashContext::CrashContextExtension))
				{
					const bool bIsReadOnly = true;
					Crashes.Add(MakeShared<FCrashContext>(FilenameOrDirectory / Filename, bIsReadOnly));
				}
				else if (ErrorReport.FindFirstReportFileWithExtension(Filename, TEXT(".xml")))
				{
					const bool bIsReadOnly = true;
					Crashes.Add(MakeShared<FCrashWERContext>(FilenameOrDirectory / Filename, bIsReadOnly));
				}
			}
			return true;
		}
	);

#if 0 // FCrashProperties do not load by default. Uncomment this for debugging
	for (TSharedRef<FPrimaryCrashProperties>& Crash : Crashes)
	{
		Crash->EngineModeEx.AsString();
		Crash->PlatformFullName.AsString();
		Crash->CommandLine.AsString();
		Crash->UserName.AsString();
		Crash->LoginId.AsString();
		Crash->EpicAccountId.AsString();
		Crash->GameSessionID.AsString();
		Crash->CallStack.AsString();
		Crash->PCallStack.AsString();
		Crash->PCallStackHashProperty.AsString();
		Crash->SourceContext.AsString();
		Crash->Modules.AsString();
		Crash->UserDescription.AsString();
		Crash->UserActivityHint.AsString();
		Crash->ErrorMessage.AsString();
		Crash->FullCrashDumpLocation.AsString();
		Crash->TimeOfCrash.AsInt64();
		Crash->bAllowToBeContacted.AsBool();
		Crash->CrashReporterMessage.AsString();
		Crash->PlatformCallbackResult.AsInt64();
		Crash->CrashReportClientVersion.AsString();
		Crash->CPUBrand.AsString();
	}
#endif

	return Crashes;
}

void FCrashDiagnosticsModule::AddCrashesToDataStorage(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	const TArray<TSharedRef<FPrimaryCrashProperties>> Crashes = RetrieveSavedCrashes();
	AddCrashesToDataStorage(DataStorage, Crashes);
}

void FCrashDiagnosticsModule::AddCrashesToDataStorage(UE::Editor::DataStorage::ICoreProvider& DataStorage, const TArray<TSharedRef<FPrimaryCrashProperties>>& Crashes)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::CrashDiagnostics;

	// Table is guaranteed to exist, registered by UTedsEditorCrashDataStorageFactory::RegisterTables
	TableHandle CrashTable = DataStorage.FindTable(DataTableName);
	check(CrashTable != InvalidTableHandle);

	bool bHadCrashLastSession = false;
	RowHandle LatestNewCrashRow = InvalidRowHandle;
	FDateTime LatestNewCrashTime;
	for (const TSharedRef<FPrimaryCrashProperties>& Crash : Crashes)
	{
		FMapKey Key = FMapKey(Crash->CrashGUID);
		RowHandle Row = DataStorage.LookupMappedRow(MappingDomain, Key);
		FDateTime CrashTime(Crash->TimeOfCrash.AsInt64());

		if (!DataStorage.IsRowAvailable(Row))
		{
			Row = DataStorage.AddRow(CrashTable);

			FString Folder = FPaths::GetPath(Crash->GetXmlFilepath());
			const FPlatformErrorReport ErrorReport(Folder);
			FEditorCrashFileReportsColumn CrashReports{ .XmlFilePath = Crash->GetXmlFilepath(), .ReportFilePaths = ErrorReport.GetFilesToUpload() };
			// The known issues file is not a crash report, so the panel must not list it
			CrashReports.ReportFilePaths.RemoveAll(&FCrashKnownIssuesManager::IsKnownIssuesFile);

			if (FString Filename; ErrorReport.FindFirstReportFileWithExtension(Filename, TEXT(".log")))
			{
				CrashReports.LogFilePath = ErrorReport.GetReportDirectory() / MoveTemp(Filename);
			}

			DataStorage.AddColumn<FEditorCrashFileReportsColumn>(Row, MoveTemp(CrashReports));
			DataStorage.AddColumn<FEditorCrashGUIDColumn>(Row, { .CrashGUID = Crash->CrashGUID });
			DataStorage.AddColumn<FEditorCrashTimeColumn>(Row, {
				.TimeOfCrash = CrashTime,
				.TimeOfCrashString = FText::AsDateTime(CrashTime)
			});
			DataStorage.AddColumn<FEditorCrashTypeColumn>(Row, { .CrashType = Crash->CrashType });
			// The crash panel query selects these columns, so every row needs them even when the value is empty
			DataStorage.AddColumn<FEditorCrashEngineVersionColumn>(Row, { .EngineVersion = Crash->EngineVersion.IsEmpty() ? FString() : Crash->EngineVersion.ToString() });
			DataStorage.AddColumn<FEditorCrashUserActivityHintColumn>(Row, { .UserActivityHint = Crash->UserActivityHint.AsString().TrimStartAndEnd() });
			if (FString ErrorMessage = Crash->ErrorMessage.AsString().TrimStartAndEnd(); !ErrorMessage.IsEmpty())
			{
				DataStorage.AddColumn<FEditorCrashErrorMessageColumn>(Row, { .ErrorMessage = MoveTemp(ErrorMessage) });
			}
			if (FString CallStack = Crash->CallStack.AsString().TrimStartAndEnd(); !CallStack.IsEmpty())
			{
				DataStorage.AddColumn<FEditorCrashCallStackColumn>(Row, { .CallStack = MoveTemp(CallStack) });
			}
			if (FString SourceContext = Crash->SourceContext.AsString().TrimStartAndEnd(); !SourceContext.IsEmpty())
			{
				DataStorage.AddColumn<FEditorCrashSourceContextColumn>(Row, { .SourceContext = MoveTemp(SourceContext) });
			}
			if (Crash->bIsEnsure)
			{
				DataStorage.AddColumn<FEditorCrashIsEnsureTag>(Row);
			}
			if (Crash->CrashType == FGenericCrashContext::CrashTypeStall)
			{
				DataStorage.AddColumn<FEditorCrashIsStallTag>(Row);
			}
			if (Crash->bIsOOM)
			{
				DataStorage.AddColumn<FEditorCrashIsOOMTag>(Row);
			}

			// The crash panel does not list ensures or crashes with no error message, so they must not count as new
			if (PreviousSessionStartTime != FDateTime()
				&& CrashTime > PreviousSessionStartTime
				&& !Crash->bIsEnsure
				&& DataStorage.HasColumns<FEditorCrashErrorMessageColumn>(Row))
			{
				bHadCrashLastSession = true;
				if (!DataStorage.HasColumns<FEditorCrashIsNewTag>(Row))
				{
					DataStorage.AddColumn<FEditorCrashIsNewTag>(Row);
				}
				// Pick the latest crash which can get a known issues query
				if (CrashTime > LatestNewCrashTime && KnownIssuesManager->CanQueryKnownIssues(DataStorage, Row))
				{
					LatestNewCrashRow = Row;
					LatestNewCrashTime = CrashTime;
				}
			}

			DataStorage.MapRow(MappingDomain, Key, Row);

			KnownIssuesManager->LoadSavedKnownIssues(DataStorage, Row);
		}
	}

	// No point looking for information on the latest crash if we cannot tell the user.
	// Also, we do not send an automatic query if the user has opted out of sending bug report data
	if (LatestNewCrashRow != InvalidRowHandle
		&& Private::IsInteractiveSession()
		&& GetDefault<UCrashReportsPrivacySettings>()->bSendUnattendedBugReports
		&& !DataStorage.HasColumns<FEditorCrashKnownIssuesFoundTag>(LatestNewCrashRow))
	{
		KnownIssuesManager->QueryKnownIssues(DataStorage, LatestNewCrashRow, ECrashKnownIssuesQueryTrigger::Startup);
	}

	{
		// Table is guaranteed to exist, registered by UTedsEditorCrashDataStorageFactory::RegisterTables
		TableHandle GlobalTable = DataStorage.FindTable(GlobalTableName);
		check(GlobalTable != InvalidTableHandle);

		const FMapKey StateKey(LastSessionCrashStateRowKey);
		RowHandle StateRow = DataStorage.LookupMappedRow(MappingDomain, StateKey);
		if (!DataStorage.IsRowAvailable(StateRow))
		{
			StateRow = DataStorage.AddRow(GlobalTable);
			DataStorage.MapRow(MappingDomain, StateKey, StateRow);
		}

		if (bHadCrashLastSession && !DataStorage.HasColumns<FEditorCrashLastSessionTag>(StateRow))
		{
			DataStorage.AddColumn<FEditorCrashLastSessionTag>(StateRow);
			DataStorage.AddColumn<FEditorPerformanceWarningColumn>(StateRow, {
				.Instigator = FName("CrashDiagnostics"),
				.Message = LOCTEXT("LastSessionCrashWarning", "The editor crashed in the previous session.")
			});
		}
	}
}

void FCrashDiagnosticsModule::AddCrashesToDataStorageAsync()
{
	AsyncTask(ENamedThreads::AnyBackgroundThreadNormalTask, []()
	{
		TArray<TSharedRef<FPrimaryCrashProperties>> Crashes = RetrieveSavedCrashes();

		AsyncTask(ENamedThreads::GameThread, [Crashes = MoveTemp(Crashes)]() mutable
		{
			using namespace UE::Editor::DataStorage;
			using namespace UE::Editor::CrashDiagnostics;

			ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			FCrashDiagnosticsModule* CrashDiagnosticsModule = Get();
			if (!CrashDiagnosticsModule || !DataStorage)
			{
				return;
			}

			TPromise<FDelegateHandle> HandlePromise;
			TSharedFuture<FDelegateHandle> FutureHandle = HandlePromise.GetFuture().Share();
			FDelegateHandle Handle = DataStorage->OnUpdate().AddLambda([Crashes = MoveTemp(Crashes), FutureHandle]()
			{
				ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
				if (DataStorage)
				{
					if (FCrashDiagnosticsModule* CrashDiagnosticsModule = Get())
					{
						CrashDiagnosticsModule->AddCrashesToDataStorage(*DataStorage, Crashes);
					}
					DataStorage->OnUpdate().Remove(FutureHandle.Get());
				}
			});
			HandlePromise.SetValue(Handle);
		});
	});
}

void FCrashDiagnosticsModule::LoadCrashDiagnosticsSettings()
{
	UCrashDiagnosticsSettings* Settings = GetMutableDefault<UCrashDiagnosticsSettings>();
	Settings->LoadConfig();
	PreviousSessionStartTime = Settings->LastSessionStartTime;
}

void FCrashDiagnosticsModule::SaveCrashDiagnosticsSettings()
{
	GetMutableDefault<UCrashDiagnosticsSettings>()->SaveConfig();
}

bool FCrashDiagnosticsModule::HasCrashedLastSession() const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage)
	{
		return false;
	}

	const UTedsEditorCrashDataStorageFactory* Factory = DataStorage->FindFactory<UTedsEditorCrashDataStorageFactory>();
	const QueryHandle Handle = ensure(Factory) ? Factory->GetHasCrashedLastSessionQueryHandle() : InvalidQueryHandle;
	const FQueryResult Result = Handle != InvalidQueryHandle ? DataStorage->RunQuery(Handle) : FQueryResult();
	return Result.Count > 0;
}

bool FCrashDiagnosticsModule::HasUnreadCrashes() const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage)
	{
		return false;
	}

	const UTedsEditorCrashDataStorageFactory* Factory = DataStorage->FindFactory<UTedsEditorCrashDataStorageFactory>();
	const QueryHandle Handle = ensure(Factory) ? Factory->GetHasUnreadCrashesQueryHandle() : InvalidQueryHandle;
	const FQueryResult Result = Handle != InvalidQueryHandle ? DataStorage->RunQuery(Handle) : FQueryResult();
	return Result.Count > 0;
}

void FCrashDiagnosticsModule::MarkCrashAsRead(UE::Editor::DataStorage::ICoreProvider& DataStorage, FTedsRowHandle CrashRow)
{
	using namespace UE::Editor::DataStorage;
	DataStorage.RemoveColumn<FEditorCrashIsNewTag>(CrashRow);

	if (HasUnreadCrashes())
	{
		return;
	}

	const FTedsRowHandle StateRow = DataStorage.LookupMappedRow(MappingDomain, FMapKey(LastSessionCrashStateRowKey));
	if (DataStorage.IsRowAvailable(StateRow))
	{
		DataStorage.RemoveColumn<FEditorPerformanceWarningColumn>(StateRow);
	}
}

TSharedRef<SWidget> FCrashDiagnosticsModule::CreateCrashLogPanel()
{
	return SNew(UE::Editor::CrashDiagnostics::SEditorCrashesPanel);
}

template <typename T>
TSharedPtr<T> FindFirstDescendant(const TSharedRef<SWidget>& Root, FName RealWidgetClassName = NAME_None)
{
	if (Root->GetType() == (RealWidgetClassName.IsNone() ? T::StaticWidgetClass().GetWidgetType() : RealWidgetClassName))
	{
		return StaticCastSharedRef<T>(Root);
	}
	if (FChildren* Children = Root->GetChildren())
	{
		for (int32 i = 0; i < Children->Num(); ++i)
		{
			if (TSharedPtr<T> Result = FindFirstDescendant<T>(Children->GetChildAt(i), RealWidgetClassName))
			{
				return Result;
			}
		}
	}
	return nullptr;
}

TSharedRef<SWidget> FCrashDiagnosticsModule::DecorateButtonWithUnreadBadge(TSharedRef<SWidget> InWidget)
{
	FCrashDiagnosticsModule* Module = Get();
	if (!Module)
	{
		return InWidget;
	}

	// SLayeredImage does not have a class
	TSharedPtr<SLayeredImage> LayeredImage = FindFirstDescendant<SLayeredImage>(InWidget, "SLayeredImage");
	if (LayeredImage)
	{
		LayeredImage->AddLayer(TAttribute<const FSlateBrush*>::CreateLambda([]()
		{
			const FCrashDiagnosticsModule* Module = Get();
			return Module ? Module->GetUnreadBadgeIcon() : nullptr;
		}));
	}
	return InWidget;
}

const FSlateBrush* FCrashDiagnosticsModule::GetUnreadBadgeIcon() const
{
	return HasUnreadCrashes() ? FAppStyle::Get().GetBrush("Icons.BadgeModified") : nullptr;
}

void FCrashDiagnosticsModule::OnEditorInitialized(double TimeToInitializeEditor)
{
	LoadCrashDiagnosticsSettings();
	// A crash before an unattended session stays new for the next interactive session
	if (Private::IsInteractiveSession())
	{
		UCrashDiagnosticsSettings* Settings = GetMutableDefault<UCrashDiagnosticsSettings>();
		Settings->LastSessionStartTime = FDateTime::UtcNow();
		Settings->SaveConfig();
	}

	{
		using namespace UE::Editor::DataStorage;
		auto StartupOperations = []()
		{
			if (FCrashDiagnosticsModule* CrashDiagnosticsModule = Get())
			{
				CrashDiagnosticsModule->AddCrashesToDataStorageAsync();
			}
		};

		if (AreEditorDataStorageFeaturesEnabled())
		{
			StartupOperations();
		}
		else
		{
			OnEditorDataStorageFeaturesEnabled().AddLambda([StartupOperations = MoveTemp(StartupOperations)]()
			{
				StartupOperations();
			});
		}
	}
}

FCrashKnownIssuesManager& FCrashDiagnosticsModule::GetKnownIssuesManager()
{
	return *KnownIssuesManager;
}

}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(UE::Editor::CrashDiagnostics::FCrashDiagnosticsModule, CrashDiagnostics)