// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SZenBenchmarks.h"

#include "Async/Async.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "DesktopPlatformModule.h"
#include "Experimental/ZenServerInterface.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformMisc.h"
#include "Http/HttpHostBuilder.h"
#include "IDesktopPlatform.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/MonitoredProcess.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Tasks/Task.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

DEFINE_LOG_CATEGORY_STATIC(LogZenBenchmarks, Log, All);

#define LOCTEXT_NAMESPACE "SZenBenchmarks"

namespace UE::ZenBenchmarks::Private
{

	/**
	 * Wraps a command line value in quotes; benchmark paths and URLs routinely contain spaces or reserved characters.
	 * Embedded quotes are dropped, and so are trailing backslashes: the Windows command line parser would read one as
	 * escaping the closing quote and swallow every option that follows.
	 */
	static FString Quoted(const FString& Value)
	{
		FString Clean = Value.Replace(TEXT("\""), TEXT(""));
		while (Clean.EndsWith(TEXT("\\")))
		{
			Clean.LeftChopInline(1, EAllowShrinking::No);
		}
		return FString::Printf(TEXT("\"%s\""), *Clean);
	}

	/**
	 * Absolute, forward slashes only, and no trailing slash except on a bare drive root. Relative input is resolved against
	 * this process's working directory here, because zen runs with a different one. A UNC prefix is kept as "//", so the
	 * engine's duplicate-slash removal is deliberately not used.
	 */
	static FString NormalizeDiskPath(const FString& Path)
	{
		FString Normalized = Path.TrimStartAndEnd().Replace(TEXT("\\"), TEXT("/"));
		const bool bIsUnc = Normalized.StartsWith(TEXT("//"));
		if (!bIsUnc && FPaths::IsRelative(Normalized))
		{
			Normalized = FPaths::ConvertRelativePathToFull(Normalized);
		}
		while (Normalized.Len() > 1 && Normalized.EndsWith(TEXT("/")) && !(Normalized.Len() == 3 && Normalized[1] == TEXT(':')))
		{
			Normalized.LeftChopInline(1, EAllowShrinking::No);
		}
		if (Normalized.Len() == 2 && Normalized[1] == TEXT(':'))
		{
			Normalized += TEXT("/");
		}
		return Normalized;
	}
}

UE::Tasks::TTask<FString> SZenBenchmarks::SharedZenHostLookup;
UE::Tasks::TTask<FString> SZenBenchmarks::CloudHostLookup;

void SZenBenchmarks::WaitForPendingWork()
{
	for (UE::Tasks::TTask<FString>* Lookup : { &SharedZenHostLookup, &CloudHostLookup })
	{
		if (Lookup->IsValid())
		{
			Lookup->Wait();
		}
	}
}

void SZenBenchmarks::Construct(const FArguments& InArgs)
{
	using namespace UE::ZenBenchmarks::Private;

	ZenServiceInstance = InArgs._ZenServiceInstance;
	CloudServiceHost = InArgs._CloudServiceHost;
	SharedZenHosts = ReadStorageServerHostsFromConfig(TEXT("Shared"));
	if (!SharedZenHosts.IsEmpty())
	{
		StartHostLookup(SharedZenHostLookup, SharedZenHosts);
	}
	if (!CloudServiceHost.IsSet())
	{
		// No application connection to defer to, so the configured cloud entry stands in, resolved the way the cloud connection itself would resolve it.
		CloudHosts = ReadStorageServerHostsFromConfig(TEXT("Cloud"));
		if (!CloudHosts.IsEmpty())
		{
			StartHostLookup(CloudHostLookup, CloudHosts);
		}
	}

	// The cloud service host may only be known once the host application has connected; before that the local server is the useful target.
	HttpUrl = GetCloudServiceUrl();
	if (HttpUrl.IsEmpty())
	{
		HttpUrl = GetLocalZenUrl();
	}
	DiskPath = InArgs._DefaultDiskPath;

	// Same tab treatment as SBuildArtifactContentsViewer: filled, outlined tab shapes derived from the docking tab style.
	{
		const FDockTabStyle& DockTabStyle = FCoreStyle::Get().GetWidgetStyle<FDockTabStyle>("Docking.Tab");
		const FVector4 TabCornerRadius(4.0f, 4.0f, 0.0f, 0.0f);

		InactiveTabButtonStyle = FButtonStyle()
			.SetNormal(FSlateRoundedBoxBrush(FStyleColors::Header, TabCornerRadius, FStyleColors::InputOutline, 1.0f))
			.SetHovered(FSlateRoundedBoxBrush(FStyleColors::Dropdown, TabCornerRadius, FStyleColors::DropdownOutline, 1.0f))
			.SetPressed(FSlateRoundedBoxBrush(FStyleColors::Hover, TabCornerRadius, FStyleColors::DropdownOutline, 1.0f))
			.SetNormalForeground(DockTabStyle.NormalForegroundColor)
			.SetHoveredForeground(DockTabStyle.HoveredForegroundColor)
			.SetPressedForeground(DockTabStyle.ActiveForegroundColor)
			.SetNormalPadding(DockTabStyle.TabPadding)
			.SetPressedPadding(DockTabStyle.TabPadding);

		const FSlateRoundedBoxBrush ActiveTabBrush(FStyleColors::Dropdown, TabCornerRadius, FStyleColors::Primary, 1.0f);
		ActiveTabButtonStyle = FButtonStyle()
			.SetNormal(ActiveTabBrush)
			.SetHovered(ActiveTabBrush)
			.SetPressed(ActiveTabBrush)
			.SetNormalForeground(DockTabStyle.ActiveForegroundColor)
			.SetHoveredForeground(DockTabStyle.ActiveForegroundColor)
			.SetPressedForeground(DockTabStyle.ActiveForegroundColor)
			.SetNormalPadding(DockTabStyle.TabPadding)
			.SetPressedPadding(DockTabStyle.TabPadding);
	}

	ChildSlot
	[
		SNew(SVerticalBox)

		// Header
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.0f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Header", "Benchmarks"))
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SSeparator)
		]

		// Tab bar
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.0f, 4.0f, 4.0f, 0.0f)
		[
			SAssignNew(TabBar, SHorizontalBox)
		]

		// Content area, one panel per benchmark
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		.Padding(4.0f, 0.0f, 4.0f, 4.0f)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
			.Padding(8.0f)
			[
				SNew(SWidgetSwitcher)
				.WidgetIndex_Lambda([this]() { return static_cast<int32>(SelectedBenchmark); })

				+ SWidgetSwitcher::Slot()
				[
					BuildPanel(EBenchmark::Http, BuildHttpSettings())
				]

				+ SWidgetSwitcher::Slot()
				[
					BuildPanel(EBenchmark::Disk, BuildDiskSettings())
				]
			]
		]
	];

	RebuildTabBar();
}

SZenBenchmarks::~SZenBenchmarks()
{
	// FMonitoredProcess cancels a still-running process and joins its thread in its destructor; the delegates hold only weak
	// pointers to this widget, so anything they marshal to the game thread after this point is dropped.
	Process.Reset();
}

void SZenBenchmarks::RebuildTabBar()
{
	TabBar->ClearChildren();
	for (int32 Index = 0; Index < static_cast<int32>(EBenchmark::Count); ++Index)
	{
		const EBenchmark Benchmark = static_cast<EBenchmark>(Index);
		const bool bIsActive = Benchmark == SelectedBenchmark;
		const FText Title = Benchmark == EBenchmark::Http ? LOCTEXT("NetworkTab", "Network") : LOCTEXT("DiskTab", "Disk");

		TabBar->AddSlot()
		.AutoWidth()
		.Padding(0.0f, 0.0f, 2.0f, 0.0f)
		[
			SNew(SButton)
			.ButtonStyle(bIsActive ? &ActiveTabButtonStyle : &InactiveTabButtonStyle)
			.OnClicked_Lambda([this, Benchmark]()
			{
				SetActiveBenchmark(Benchmark);
				return FReply::Handled();
			})
			[
				SNew(STextBlock)
				.Text(Title)
			]
		];
	}
}

void SZenBenchmarks::SetActiveBenchmark(EBenchmark Benchmark)
{
	if (SelectedBenchmark != Benchmark)
	{
		SelectedBenchmark = Benchmark;
		RebuildTabBar();
	}
}

TSharedRef<SWidget> SZenBenchmarks::BuildPanel(EBenchmark Benchmark, const TSharedRef<SWidget>& Settings)
{
	FBenchmarkOutput& PanelOutput = GetOutput(Benchmark);

	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			Settings
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 8.0f)
		[
			SNew(SSeparator)
		]

		// Toolbar: the same three actions in the same order on both tabs, status to their right.
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 8.0f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SButton)
				.Text(LOCTEXT("RunButton", "Run"))
				.IsEnabled(this, &SZenBenchmarks::IsIdle)
				.OnClicked(this, &SZenBenchmarks::OnRunClicked)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SButton)
				.Text(LOCTEXT("CancelButton", "Cancel"))
				.IsEnabled_Lambda([this, Benchmark]() { return IsRunning() && RunningBenchmark == Benchmark; })
				.OnClicked(this, &SZenBenchmarks::OnCancelClicked)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("CopyButton", "Copy Output"))
				.ToolTipText(LOCTEXT("CopyButton_ToolTip", "Copy this benchmark's output to the clipboard once the run has finished"))
				.IsEnabled_Lambda([this, Benchmark]() { return IsIdle() && !GetOutput(Benchmark).Text.IsEmpty(); })
				.OnClicked(this, &SZenBenchmarks::OnCopyClicked)
			]

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			.Padding(12.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 9))
				.ColorAndOpacity(FStyleColors::Foreground.GetSpecifiedColor() * 0.6f)
				.Text_Lambda([this, Benchmark]() { return GetOutput(Benchmark).Status; })
			]
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SAssignNew(PanelOutput.Box, SMultiLineEditableTextBox)
			.IsReadOnly(true)
			.Font(FCoreStyle::GetDefaultFontStyle("Mono", 9))
			.HintText(LOCTEXT("OutputHint", "Benchmark output appears here."))
		];
}

void SZenBenchmarks::AddSettingRow(const TSharedRef<SGridPanel>& Grid, int32& InOutRow, const FText& Label, const TSharedRef<SWidget>& Control)
{
	Grid->AddSlot(0, InOutRow)
	.Padding(0.0f, 4.0f, 12.0f, 4.0f)
	.VAlign(VAlign_Center)
	[
		SNew(STextBlock)
		.Text(Label)
	];

	Grid->AddSlot(1, InOutRow)
	.Padding(0.0f, 4.0f, 0.0f, 4.0f)
	.VAlign(VAlign_Center)
	[
		Control
	];

	++InOutRow;
}

TSharedRef<SWidget> SZenBenchmarks::BuildHttpSettings()
{
	TSharedRef<SGridPanel> Grid = SNew(SGridPanel).FillColumn(1, 1.0f);
	int32 Row = 0;

	AddSettingRow(Grid, Row, LOCTEXT("UrlLabel", "URL"),
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		[
			SNew(SEditableTextBox)
			.Text_Lambda([this]() { return FText::FromString(HttpUrl); })
			.OnTextCommitted_Lambda([this](const FText& NewText, ETextCommit::Type) { HttpUrl = NewText.ToString().TrimStartAndEnd(); })
			.IsEnabled(this, &SZenBenchmarks::IsIdle)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("UseCloudServiceUrl", "Cloud"))
			.ToolTipText_Lambda([this]()
			{
				return GetCloudServiceUrl().IsEmpty()
					? LOCTEXT("UseCloudServiceUrl_Unavailable_ToolTip", "No cloud service is connected or configured ([StorageServers] Cloud)")
					: LOCTEXT("UseCloudServiceUrl_ToolTip", "Use the readiness endpoint of the connected cloud service, or of the nearest configured cloud host");
			})
			.IsEnabled_Lambda([this]() { return IsIdle() && !GetCloudServiceUrl().IsEmpty(); })
			.OnClicked_Lambda([this]() { HttpUrl = GetCloudServiceUrl(); return FReply::Handled(); })
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("UseSharedZenUrl", "Shared Zen"))
			.ToolTipText_Lambda([this]()
			{
				return SharedZenHosts.IsEmpty()
					? LOCTEXT("UseSharedZenUrl_Unconfigured_ToolTip", "No shared Zen DDC is configured ([StorageServers] Shared)")
					: LOCTEXT("UseSharedZenUrl_ToolTip", "Use the readiness endpoint of the nearest configured shared Zen DDC host");
			})
			.IsEnabled_Lambda([this]() { return IsIdle() && !SharedZenHosts.IsEmpty(); })
			.OnClicked_Lambda([this]() { HttpUrl = GetConfiguredHostUrl(SharedZenHostLookup, SharedZenHosts); return FReply::Handled(); })
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("UseLocalZenUrl", "Local Zen"))
			.ToolTipText(LOCTEXT("UseLocalZenUrl_ToolTip", "Use the readiness endpoint of the local zen server"))
			.IsEnabled_Lambda([this]() { return IsIdle() && !GetLocalZenUrl().IsEmpty(); })
			.OnClicked_Lambda([this]() { HttpUrl = GetLocalZenUrl(); return FReply::Handled(); })
		]);

	AddSettingRow(Grid, Row, LOCTEXT("RequestCount", "Requests"),
		BuildIntegerField(LOCTEXT("RequestCount_ToolTip", "Number of requests to send"), HttpRequestCount, 1));

	AddSettingRow(Grid, Row, LOCTEXT("HttpConcurrency", "Concurrency"),
		BuildIntegerField(LOCTEXT("HttpConcurrency_ToolTip", "Number of concurrent threads"), HttpConcurrency, 1));

	AddSettingRow(Grid, Row, LOCTEXT("HttpOptions", "Options"),
		BuildCheckBox(LOCTEXT("UseHead", "HEAD requests"), LOCTEXT("UseHead_ToolTip", "Send HEAD instead of GET, measuring latency without downloading bodies"), bHttpUseHead));

	return Grid;
}

TSharedRef<SWidget> SZenBenchmarks::BuildDiskSettings()
{
	TSharedRef<SGridPanel> Grid = SNew(SGridPanel).FillColumn(1, 1.0f);
	int32 Row = 0;

	AddSettingRow(Grid, Row, LOCTEXT("PathLabel", "Directory"),
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		[
			SNew(SEditableTextBox)
			.Text_Lambda([this]() { return FText::FromString(DiskPath); })
			.OnTextCommitted_Lambda([this](const FText& NewText, ETextCommit::Type) { DiskPath = NewText.ToString().TrimStartAndEnd(); })
			.ToolTipText(LOCTEXT("Path_ToolTip", "Directory the benchmark writes and deletes its test files in; pick one on the drive you want to measure"))
			.IsEnabled(this, &SZenBenchmarks::IsIdle)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(4.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("Browse", "Browse..."))
			.IsEnabled(this, &SZenBenchmarks::IsIdle)
			.OnClicked(this, &SZenBenchmarks::OnBrowseClicked)
		]);

	AddSettingRow(Grid, Row, LOCTEXT("DiskConcurrency", "Concurrency"),
		BuildIntegerField(LOCTEXT("DiskConcurrency_ToolTip", "Number of concurrent threads"), DiskConcurrency, 1));

	AddSettingRow(Grid, Row, LOCTEXT("FileSize", "File size (MiB)"),
		BuildIntegerField(LOCTEXT("FileSize_ToolTip", "Size of each sequential test file"), DiskFileSizeMiB, 1));

	AddSettingRow(Grid, Row, LOCTEXT("FileCount", "Small files"),
		BuildIntegerField(LOCTEXT("FileCount_ToolTip", "Number of small files to create and delete in the file operations test"), DiskFileCount, 1));

	AddSettingRow(Grid, Row, LOCTEXT("RandomOps", "Random ops"),
		BuildIntegerField(LOCTEXT("RandomOps_ToolTip", "Number of random I/O operations per thread"), DiskRandomOps, 1));

	AddSettingRow(Grid, Row, LOCTEXT("TestsLabel", "Tests"),
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 12.0f, 0.0f)
		[
			BuildCheckBox(LOCTEXT("TestSeq", "Sequential"), LOCTEXT("TestSeq_ToolTip", "Sequential read and write bandwidth"), bDiskSequential)
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 12.0f, 0.0f)
		[
			BuildCheckBox(LOCTEXT("TestRand", "Random"), LOCTEXT("TestRand_ToolTip", "Random read and write I/O"), bDiskRandom)
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 12.0f, 0.0f)
		[
			BuildCheckBox(LOCTEXT("TestOps", "File operations"), LOCTEXT("TestOps_ToolTip", "Small file create and delete throughput"), bDiskFileOps)
		]
		+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 12.0f, 0.0f)
		[
			BuildCheckBox(LOCTEXT("TestClone", "Clone"), LOCTEXT("TestClone_ToolTip", "File clone (block copy) throughput"), bDiskClone)
		]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			BuildCheckBox(LOCTEXT("TestSync", "Sync latency"), LOCTEXT("TestSync_ToolTip", "Flush-to-disk latency; runs for ten seconds"), bDiskSync)
		]);

	AddSettingRow(Grid, Row, LOCTEXT("DiskOptions", "Options"),
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 12.0f, 0.0f)
		[
			BuildCheckBox(LOCTEXT("Buffered", "Buffered I/O"), LOCTEXT("Buffered_ToolTip", "Use the OS page cache instead of direct I/O; read results may then reflect memory rather than the disk"), bDiskBuffered)
		]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			BuildCheckBox(LOCTEXT("PurgeFirst", "Purge the OS file cache first (asks for administrator approval)"), LOCTEXT("PurgeFirst_ToolTip", "Run zen bench purge before the benchmark so cached file data does not inflate the results. Windows asks for administrator approval."), bPurgeCacheFirst)
		]);

	return Grid;
}

TSharedRef<SWidget> SZenBenchmarks::BuildIntegerField(const FText& ToolTip, int32& Value, int32 MinValue)
{
	// The bound field is a member of this widget, so a raw pointer captured here lives exactly as long as the lambdas do.
	int32* ValuePtr = &Value;
	return SNew(SBox)
		.WidthOverride(110.0f)
		.HAlign(HAlign_Left)
		.ToolTipText(ToolTip)
		[
			SNew(SNumericEntryBox<int32>)
			.Value_Lambda([ValuePtr]() { return TOptional<int32>(*ValuePtr); })
			.OnValueCommitted_Lambda([ValuePtr, MinValue](int32 NewValue, ETextCommit::Type) { *ValuePtr = FMath::Max(NewValue, MinValue); })
			.MinValue(TOptional<int32>(MinValue))
			.IsEnabled(this, &SZenBenchmarks::IsIdle)
		];
}

TSharedRef<SWidget> SZenBenchmarks::BuildCheckBox(const FText& Label, const FText& ToolTip, bool& Value)
{
	bool* ValuePtr = &Value;
	return SNew(SCheckBox)
		.ToolTipText(ToolTip)
		.IsChecked_Lambda([ValuePtr]() { return *ValuePtr ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
		.OnCheckStateChanged_Lambda([ValuePtr](ECheckBoxState NewState) { *ValuePtr = NewState == ECheckBoxState::Checked; })
		.IsEnabled(this, &SZenBenchmarks::IsIdle)
		[
			SNew(STextBlock)
			.Text(Label)
		];
}

SZenBenchmarks::FBenchmarkOutput& SZenBenchmarks::GetOutput(EBenchmark Benchmark)
{
	return Benchmark == EBenchmark::Http ? HttpOutput : DiskOutput;
}

const SZenBenchmarks::FBenchmarkOutput& SZenBenchmarks::GetOutput(EBenchmark Benchmark) const
{
	return Benchmark == EBenchmark::Http ? HttpOutput : DiskOutput;
}

FString SZenBenchmarks::GetCloudServiceUrl() const
{
	const FString Host = CloudServiceHost.Get(FString());
	if (!Host.IsEmpty())
	{
		return Host / TEXT("health/ready");
	}
	// Empty while the application is still connecting, or because it supplied nothing at all; only in the latter case were the configured hosts read.
	return GetConfiguredHostUrl(CloudHostLookup, CloudHosts);
}

FString SZenBenchmarks::GetLocalZenUrl() const
{
	const TSharedPtr<UE::Zen::FZenServiceInstance> Instance = ZenServiceInstance.Get(nullptr);
	if (!Instance.IsValid())
	{
		return FString();
	}
	return Instance->GetEndpoint().GetURL() / TEXT("health/ready");
}

FString SZenBenchmarks::ReadStorageServerHostsFromConfig(const TCHAR* Entry)
{
	// Mirrors how the cache stores resolve these entries: Host=, then the named environment variable, then the named command line switch. The Cloud entry names no overrides, so only Host= applies to it.
	FString Config;
	if (!GConfig || !GConfig->GetString(TEXT("StorageServers"), Entry, Config, GEngineIni))
	{
		return FString();
	}

	FString Hosts;
	FParse::Value(*Config, TEXT("Host="), Hosts);

	FString EnvironmentVariable;
	if (FParse::Value(*Config, TEXT("EnvHostOverride="), EnvironmentVariable) && !EnvironmentVariable.IsEmpty())
	{
		const FString EnvironmentHosts = FPlatformMisc::GetEnvironmentVariable(*EnvironmentVariable);
		if (!EnvironmentHosts.IsEmpty())
		{
			Hosts = EnvironmentHosts;
		}
	}

	FString CommandLineSwitch;
	if (FParse::Value(*Config, TEXT("CommandLineHostOverride="), CommandLineSwitch) && !CommandLineSwitch.IsEmpty())
	{
		FString CommandLineHosts;
		if (FParse::Value(FCommandLine::Get(), *(CommandLineSwitch + TEXT("=")), CommandLineHosts) && !CommandLineHosts.IsEmpty())
		{
			Hosts = CommandLineHosts;
		}
	}

	return Hosts == TEXT("None") ? FString() : Hosts;
}

FString SZenBenchmarks::GetConfiguredHostUrl(UE::Tasks::TTask<FString>& Lookup, const FString& Hosts)
{
	if (Hosts.IsEmpty())
	{
		return FString();
	}

	FString Host;
	if (Lookup.IsValid() && Lookup.IsCompleted())
	{
		Host = Lookup.GetResult();
	}
	if (Host.IsEmpty())
	{
		// The lookup has not finished, or found nothing reachable; the first configured host is the same fallback the lookup itself uses.
		Hosts.Split(TEXT(";"), &Host, nullptr);
		if (Host.IsEmpty())
		{
			Host = Hosts;
		}
		Host.TrimStartAndEndInline();
	}
	return Host / TEXT("health/ready");
}

void SZenBenchmarks::StartHostLookup(UE::Tasks::TTask<FString>& Lookup, const FString& Hosts)
{
	// Once per process, whatever the outcome. The result lives in the task itself, so there is no game-thread continuation
	// that could race a later launch, and the handle is never overwritten while a probe may still be running.
	if (Lookup.IsValid())
	{
		return;
	}

	// The probe initialises libcurl on first use, and with it the SSL module. A module can only be loaded from the game
	// thread, so load it here before the worker needs it; a host application that has not touched HTTPS yet (ZenDashboard)
	// would otherwise assert inside the task. FBuildServiceInstance::Initialize does the same for the cloud connection.
	FModuleManager::Get().LoadModule(TEXT("SSL"));

	// Same nearest-host selection the cloud service uses for its own host list; it probes the candidates, so keep it off the game thread.
	Lookup = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Hosts]()
	{
		UE::FHttpHostBuilder HostBuilder;
		HostBuilder.AddFromString(Hosts);
		TAnsiStringBuilder<256> ResolvedHost;
		double Latency = 0.0;
		HostBuilder.ResolveHost(/*WarningTimeoutSeconds*/ 1.0, /*TimeoutSeconds*/ 4.0, ResolvedHost, Latency);
		return FString(ResolvedHost.ToString());
	});
}

FString SZenBenchmarks::BuildHttpArguments() const
{
	using namespace UE::ZenBenchmarks::Private;

	FString Arguments = FString::Printf(TEXT("bench http --url %s --count %d --concurrency %d"), *Quoted(HttpUrl), HttpRequestCount, HttpConcurrency);
	if (bHttpUseHead)
	{
		Arguments += TEXT(" --method HEAD");
	}
	return Arguments;
}

FString SZenBenchmarks::BuildDiskArguments() const
{
	using namespace UE::ZenBenchmarks::Private;

	TArray<FString> Tests;
	if (bDiskSequential)
	{
		Tests.Add(TEXT("seq"));
	}
	if (bDiskRandom)
	{
		Tests.Add(TEXT("rand"));
	}
	if (bDiskFileOps)
	{
		Tests.Add(TEXT("ops"));
	}
	if (bDiskClone)
	{
		Tests.Add(TEXT("clone"));
	}
	if (bDiskSync)
	{
		Tests.Add(TEXT("sync"));
	}

	const int64 FileSizeBytes = static_cast<int64>(DiskFileSizeMiB) * 1024 * 1024;
	FString Arguments = FString::Printf(TEXT("bench disk --path %s --concurrency %d --file-size %lld --file-count %d --rand-ops %d --run %s"),
		*Quoted(DiskPath), DiskConcurrency, FileSizeBytes, DiskFileCount, DiskRandomOps, *FString::Join(Tests, TEXT(",")));
	if (bDiskBuffered)
	{
		Arguments += TEXT(" --no-direct");
	}
	return Arguments;
}

void SZenBenchmarks::StartRun()
{
	using namespace UE::ZenBenchmarks::Private;

	if (!IsIdle())
	{
		return;
	}

	RunningBenchmark = SelectedBenchmark;
	bCancelRequested = false;
	FBenchmarkOutput& Current = GetOutput(RunningBenchmark);
	Current.Text.Empty();
	Current.bDirty = false;
	Current.Box->SetText(FText::GetEmpty());

	if (SelectedBenchmark == EBenchmark::Http)
	{
		if (HttpUrl.IsEmpty())
		{
			Current.Status = LOCTEXT("StatusNoUrl", "Enter a URL to benchmark.");
			return;
		}
		StartStage(EStage::Benchmark, BuildHttpArguments());
		return;
	}

	if (DiskPath.TrimStartAndEnd().IsEmpty())
	{
		Current.Status = LOCTEXT("StatusNoPath", "Choose a directory to benchmark.");
		return;
	}
	if (!(bDiskSequential || bDiskRandom || bDiskFileOps || bDiskClone || bDiskSync))
	{
		Current.Status = LOCTEXT("StatusNoTests", "Select at least one disk test.");
		return;
	}
	// Validate, create and run against one and the same path; zen's working directory differs from ours, so a relative path would otherwise mean two places.
	DiskPath = NormalizeDiskPath(DiskPath);
	if (!IFileManager::Get().DirectoryExists(*DiskPath) && !IFileManager::Get().MakeDirectory(*DiskPath, true))
	{
		Current.Status = FText::Format(LOCTEXT("StatusNoDirectory", "Could not create the directory {0}."), FText::FromString(DiskPath));
		return;
	}

	if (bPurgeCacheFirst)
	{
		PendingBenchmarkArguments = BuildDiskArguments();
		StartStage(EStage::Purge, TEXT("bench purge"));
	}
	else
	{
		StartStage(EStage::Benchmark, BuildDiskArguments());
	}
}

void SZenBenchmarks::StartStage(EStage InStage, const FString& Arguments)
{
	const FString UtilityPath = FPaths::ConvertRelativePathToFull(UE::Zen::GetLocalInstallUtilityPath());
	if (!IFileManager::Get().FileExists(*UtilityPath))
	{
		FinishRun(FText::Format(LOCTEXT("StatusNoZen", "The zen utility was not found at {0}."), FText::FromString(UtilityPath)));
		return;
	}

	UE_LOGF(LogZenBenchmarks, Display, "Running: \"%ls\" %ls", *UtilityPath, *Arguments);
	AppendOutput(FString::Printf(TEXT("> zen %s"), *Arguments));
	if (!OutputFlushTimer.IsValid())
	{
		OutputFlushTimer = RegisterActiveTimer(0.1f, FWidgetActiveTimerDelegate::CreateSP(this, &SZenBenchmarks::FlushOutput));
	}

	Stage = InStage;
	GetOutput(RunningBenchmark).Status = InStage == EStage::Purge
		? LOCTEXT("StatusPurging", "Purging the OS file cache... approve the administrator prompt if Windows shows one.")
		: LOCTEXT("StatusRunning", "Running...");

	Process = MakeShared<FMonitoredProcess>(UtilityPath, Arguments, FPaths::GetPath(UtilityPath), /*InHidden*/ true);

	// FMonitoredProcess raises these on its own thread; the widget is only touched on the game thread.
	TWeakPtr<SZenBenchmarks> WeakThis = SharedThis(this);
	Process->OnOutput().BindLambda([WeakThis](FString Line)
	{
		AsyncTask(ENamedThreads::GameThread, [WeakThis, Line = MoveTemp(Line)]()
		{
			if (TSharedPtr<SZenBenchmarks> Widget = WeakThis.Pin())
			{
				Widget->AppendOutput(Line);
			}
		});
	});
	Process->OnCompleted().BindLambda([WeakThis](int32 ReturnCode)
	{
		AsyncTask(ENamedThreads::GameThread, [WeakThis, ReturnCode]()
		{
			if (TSharedPtr<SZenBenchmarks> Widget = WeakThis.Pin())
			{
				Widget->OnStageCompleted(ReturnCode);
			}
		});
	});
	Process->OnCanceled().BindLambda([WeakThis]()
	{
		AsyncTask(ENamedThreads::GameThread, [WeakThis]()
		{
			if (TSharedPtr<SZenBenchmarks> Widget = WeakThis.Pin())
			{
				Widget->OnStageCanceled();
			}
		});
	});

	if (!Process->Launch())
	{
		Process.Reset();
		FinishRun(FText::Format(LOCTEXT("StatusLaunchFailed", "Could not start {0}."), FText::FromString(UtilityPath)));
	}
}

void SZenBenchmarks::AppendOutput(const FString& Line)
{
	FBenchmarkOutput& Current = GetOutput(RunningBenchmark);
	if (!Current.Text.IsEmpty())
	{
		Current.Text += TEXT("\n");
	}
	Current.Text += Line;
	Current.bDirty = true;
}

EActiveTimerReturnType SZenBenchmarks::FlushOutput(double InCurrentTime, float InDeltaTime)
{
	bool bFlushedAnything = false;
	for (FBenchmarkOutput* Output : { &HttpOutput, &DiskOutput })
	{
		if (Output->bDirty)
		{
			Output->bDirty = false;
			Output->Box->SetText(FText::FromString(Output->Text));
			Output->Box->ScrollTo(ETextLocation::EndOfDocument);
			bFlushedAnything = true;
		}
	}

	// Keep ticking while a run can still produce output; once it is over and everything is shown, stop until the next run.
	if (IsRunning() || bFlushedAnything)
	{
		return EActiveTimerReturnType::Continue;
	}
	OutputFlushTimer.Reset();
	return EActiveTimerReturnType::Stop;
}

void SZenBenchmarks::OnStageCompleted(int32 ReturnCode)
{
	if (bCancelRequested)
	{
		// The process finished on its own before the cancel reached it; honour the click rather than starting the next stage.
		FinishRun(LOCTEXT("StatusCanceled", "Canceled."));
		return;
	}

	if (Stage == EStage::Purge)
	{
		// The purge is best effort: it needs elevation the user may refuse, and a stale cache only makes the results optimistic.
		if (ReturnCode != 0)
		{
			AppendOutput(FString::Printf(TEXT("Cache purge exited with code %d; running the benchmark anyway."), ReturnCode));
		}
		AppendOutput(FString());
		StartStage(EStage::Benchmark, PendingBenchmarkArguments);
		return;
	}

	FinishRun(ReturnCode == 0
		? LOCTEXT("StatusDone", "Done.")
		: FText::Format(LOCTEXT("StatusFailed", "The benchmark exited with code {0}."), FText::AsNumber(ReturnCode)));
}

void SZenBenchmarks::OnStageCanceled()
{
	FinishRun(LOCTEXT("StatusCanceled", "Canceled."));
}

void SZenBenchmarks::FinishRun(const FText& Status)
{
	Stage = EStage::Idle;
	bCancelRequested = false;
	Process.Reset();
	PendingBenchmarkArguments.Empty();
	GetOutput(RunningBenchmark).Status = Status;
}

FReply SZenBenchmarks::OnRunClicked()
{
	StartRun();
	return FReply::Handled();
}

FReply SZenBenchmarks::OnCancelClicked()
{
	if (Process.IsValid())
	{
		bCancelRequested = true;
		GetOutput(RunningBenchmark).Status = LOCTEXT("StatusCanceling", "Canceling...");
		Process->Cancel(/*InKillTree*/ true);
	}
	return FReply::Handled();
}

FReply SZenBenchmarks::OnCopyClicked()
{
	FPlatformApplicationMisc::ClipboardCopy(*GetOutput(SelectedBenchmark).Text);
	GetOutput(SelectedBenchmark).Status = LOCTEXT("StatusCopied", "Output copied to the clipboard.");
	return FReply::Handled();
}

FReply SZenBenchmarks::OnBrowseClicked()
{
	if (IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get())
	{
		const void* ParentWindowHandle = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(AsShared());
		FString ChosenPath;
		if (DesktopPlatform->OpenDirectoryDialog(ParentWindowHandle, LOCTEXT("BrowseTitle", "Choose the directory to benchmark").ToString(), DiskPath, ChosenPath))
		{
			DiskPath = ChosenPath;
		}
	}
	return FReply::Handled();
}

bool SZenBenchmarks::IsIdle() const
{
	return Stage == EStage::Idle;
}

bool SZenBenchmarks::IsRunning() const
{
	return Stage != EStage::Idle;
}

#undef LOCTEXT_NAMESPACE
