// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTF_TransientPluginTests.h"
#include "Async/Async.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/Text.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "PluginDescriptor.h"
#include "PluginReferenceDescriptor.h"
#include "Serialization/JsonSerializer.h"
#include "Tests/TransientPlugin.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTF_TransientPluginTests)

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
namespace
{
	using UE::Projects::Testing::FTransientPluginRegistry;
	// Built and serialised by the engine's own descriptor writer, so tests never hand-author .uplugin JSON.
	FString MakeDescriptor(TFunctionRef<void(FPluginDescriptor&)> Mutate, const TMap<FString, TSharedPtr<FJsonValue>>& AdditionalFields = TMap<FString, TSharedPtr<FJsonValue>>())
	{
		FPluginDescriptor Descriptor;
		Descriptor.bExplicitlyLoaded = true;
		Descriptor.EnabledByDefault = EPluginEnabledByDefault::Disabled;
		Descriptor.bCanContainContent = false;
		Mutate(Descriptor);

		return FTransientPluginRegistry::MakeDescriptorJson(Descriptor, AdditionalFields);
	}

	FString MakeLeafDescriptor()
	{
		return MakeDescriptor([](FPluginDescriptor&) {});
	}

	FString MakeDescriptorWithDependency(const FString& DependencyName, bool bActivate)
	{
		return MakeDescriptor([&DependencyName, bActivate](FPluginDescriptor& Descriptor)
		{
			FPluginReferenceDescriptor Dependency(DependencyName, true);
			Dependency.bOptional = false;
			Dependency.bActivate = bActivate;
			Descriptor.Plugins.Add(Dependency);
		});
	}

	FString NewPluginName()
	{
		return TEXT("__TransientTest_Alias_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	}
}
#endif

bool UMTFTransientPluginTest::ShouldSkip_Implementation(FString& OutReason) const
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	return Super::ShouldSkip_Implementation(OutReason);
#else
	OutReason = TEXT("Transient plugin tests require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build.");
	return true;
#endif
}

void UMTFTransientPlugin_DefinitionLifetime::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	const FString Name = NewPluginName();
	FText Error;
	TSharedPtr<IPlugin> Plugin = FTransientPluginRegistry::Register(Name, MakeLeafDescriptor(), Error);
	TEST_REQUIRE_TRUE(*(TEXT("Register succeeds: ") + Error.ToString()), Plugin.IsValid());
	ON_SCOPE_EXIT
	{
		if (Plugin)
		{
			TEST_ASSERT_TRUE(TEXT("Cleanup unregisters this test's definition"), FTransientPluginRegistry::Unregister(Plugin, Error));
		}
	};
	const FString Filename = Plugin->GetDescriptorFileName();

	TEST_ASSERT_FALSE(TEXT("No descriptor file created"), FPaths::FileExists(Filename));
	TEST_ASSERT_FALSE(TEXT("No per-registration directory created"), FPaths::DirectoryExists(Plugin->GetBaseDir()));
	TEST_ASSERT_FALSE(TEXT("Registration does not enable"), Plugin->IsEnabled());
	TEST_ASSERT_FALSE(TEXT("Registration does not mount"), Plugin->IsMounted());
	TEST_ASSERT_TRUE(TEXT("Normal lookup returns this exact instance"), IPluginManager::Get().FindPlugin(Name) == Plugin);

	TSharedPtr<const FString, ESPMode::ThreadSafe> Snapshot = FTransientPluginRegistry::ReadDescriptor(Filename);
	TEST_ASSERT_TRUE(TEXT("Canonical backing retains the exact descriptor"), Snapshot && *Snapshot == MakeLeafDescriptor());

	TSharedPtr<IPlugin> Duplicate = FTransientPluginRegistry::Register(Name, MakeLeafDescriptor(), Error);
	ON_SCOPE_EXIT
	{
		if (Duplicate && Duplicate != Plugin)
		{
			FTransientPluginRegistry::Unregister(Duplicate, Error);
		}
	};
	TEST_ASSERT_FALSE(TEXT("Duplicate rejected"), Duplicate.IsValid());

	const FString CaseAlias = Name.Replace(TEXT("Alias"), TEXT("alias"));
	TEST_ASSERT_FALSE(TEXT("Case alias has distinct spelling"), CaseAlias.Equals(Name, ESearchCase::CaseSensitive));

	TSharedPtr<IPlugin> Alias = FTransientPluginRegistry::Register(CaseAlias, MakeLeafDescriptor(), Error);
	ON_SCOPE_EXIT
	{
		if (Alias && Alias != Plugin)
		{
			FTransientPluginRegistry::Unregister(Alias, Error);
		}
	};
	TEST_ASSERT_FALSE(TEXT("Case alias rejected"), Alias.IsValid());
	TEST_ASSERT_TRUE(TEXT("Conflicts preserve original entry"), IPluginManager::Get().FindPlugin(Name) == Plugin);

	TEST_ASSERT_TRUE(TEXT("Ordinary removal works the same as for any plugin"), IPluginManager::Get().RemoveFromPluginsList(Filename, &Error));
	TEST_ASSERT_FALSE(TEXT("Removed definition stays gone until the next discovery"), IPluginManager::Get().FindPlugin(Name).IsValid());

	TSharedPtr<IPlugin> ShadowAttempt = FTransientPluginRegistry::Register(Name, MakeLeafDescriptor(), Error);
	ON_SCOPE_EXIT
	{
		if (ShadowAttempt)
		{
			FTransientPluginRegistry::Unregister(ShadowAttempt, Error);
		}
	};
	TEST_ASSERT_FALSE(TEXT("A live registration still owns its name while absent from the plugin list"), ShadowAttempt.IsValid());
	TEST_ASSERT_FALSE(TEXT("Descriptor update cannot write to disk"), Plugin->UpdateDescriptor(Plugin->GetDescriptor(), Error));

	IPluginManager::Get().RefreshPluginsList();
	TEST_ASSERT_TRUE(TEXT("Discovery restores the definition, as disk restores a real plugin"), IPluginManager::Get().FindPlugin(Name) == Plugin);

	TEST_REQUIRE_TRUE(TEXT("Owner removal succeeds"), FTransientPluginRegistry::Unregister(Plugin, Error));
	Plugin.Reset();

	TEST_ASSERT_FALSE(TEXT("Plugin lookup removed"), IPluginManager::Get().FindPlugin(Name).IsValid());
	TEST_ASSERT_FALSE(TEXT("Source lookup removed"), FTransientPluginRegistry::ReadDescriptor(Filename).IsValid());
	TEST_ASSERT_TRUE(TEXT("Existing reader remains lifetime-safe"), Snapshot && *Snapshot == MakeLeafDescriptor());

	TWeakPtr<const FString, ESPMode::ThreadSafe> WeakSnapshot = Snapshot;
	Snapshot.Reset();
	TEST_ASSERT_FALSE(TEXT("Backing reclaimed after final reader"), WeakSnapshot.IsValid());
#else
	MarkSkipped(TEXT("Transient fixture tests require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

void UMTFTransientPlugin_RejectsUnsupportedDefinition::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	auto ExpectRejected = [](const TCHAR* What, const FString& Name, const FString& Descriptor)
	{
		FText Error;
		const TSharedPtr<IPlugin> Before = IPluginManager::Get().FindPlugin(Name);

		TSharedPtr<IPlugin> Unexpected = FTransientPluginRegistry::Register(Name, Descriptor, Error);
		ON_SCOPE_EXIT
		{
			if (Unexpected && Unexpected != Before)
			{
				TEST_ASSERT_TRUE(TEXT("Unexpected registration cleaned up"), FTransientPluginRegistry::Unregister(Unexpected, Error));
			}
		};

		TEST_ASSERT_FALSE(What, Unexpected.IsValid());
		TEST_ASSERT_FALSE(*(FString(What) + TEXT(": rejection supplies a diagnostic")), Error.IsEmpty());
		TEST_ASSERT_TRUE(TEXT("Rejection leaves registry unchanged"), IPluginManager::Get().FindPlugin(Name) == Before);
	};

	ExpectRejected(TEXT("Ordinary namespace rejected"), TEXT("OrdinaryPlugin_") + FGuid::NewGuid().ToString(EGuidFormats::Digits), MakeLeafDescriptor());
	ExpectRejected(TEXT("Path traversal rejected"), NewPluginName() + TEXT("/../Escape"), MakeLeafDescriptor());

	FText SubDirError;
	TSharedPtr<IPlugin> Escaped = FTransientPluginRegistry::Register(NewPluginName(), MakeLeafDescriptor(), SubDirError, EPluginType::Project, TEXT("../../../Engine/Plugins"));
	ON_SCOPE_EXIT
	{
		if (Escaped)
		{
			FTransientPluginRegistry::Unregister(Escaped, SubDirError);
		}
	};
	TEST_ASSERT_FALSE(TEXT("Subdirectory cannot escape its plugins root"), Escaped.IsValid());
	TEST_ASSERT_FALSE(TEXT("Escaping subdirectory supplies a diagnostic"), SubDirError.IsEmpty());
	ExpectRejected(TEXT("Malformed JSON rejected"), NewPluginName(), TEXT("{broken"));
	ExpectRejected(TEXT("Array root rejected with diagnostic"), NewPluginName(), TEXT("[]"));
	ExpectRejected(TEXT("Null root rejected with diagnostic"), NewPluginName(), TEXT("null"));
	ExpectRejected(TEXT("String root rejected with diagnostic"), NewPluginName(), TEXT("\"not a descriptor\""));
	ExpectRejected(TEXT("Overlong name rejected"), NewPluginName() + FString::ChrN(128, TEXT('A')), MakeLeafDescriptor());
	ExpectRejected(TEXT("Punctuation rejected"), NewPluginName() + TEXT("-Suffix"), MakeLeafDescriptor());
	ExpectRejected(TEXT("Default-enable policy must be explicit"), NewPluginName(), MakeDescriptor([](FPluginDescriptor& Descriptor) { Descriptor.EnabledByDefault = EPluginEnabledByDefault::Unspecified; }));
	ExpectRejected(TEXT("Content-bearing definition rejected"), NewPluginName(), MakeDescriptor([](FPluginDescriptor& Descriptor) { Descriptor.bCanContainContent = true; }));
	ExpectRejected(TEXT("Default-enabled definition rejected"), NewPluginName(), MakeDescriptor([](FPluginDescriptor& Descriptor) { Descriptor.EnabledByDefault = EPluginEnabledByDefault::Enabled; }));
	ExpectRejected(TEXT("Implicitly loaded definition rejected"), NewPluginName(), MakeDescriptor([](FPluginDescriptor& Descriptor) { Descriptor.bExplicitlyLoaded = false; }));
	ExpectRejected(TEXT("Code modules rejected"), NewPluginName(), MakeDescriptor([](FPluginDescriptor& Descriptor) { Descriptor.Modules.Emplace(); }));
	ExpectRejected(TEXT("Verse rejected"), NewPluginName(), MakeDescriptor([](FPluginDescriptor& Descriptor) { Descriptor.bCanContainVerse = true; }));
	ExpectRejected(TEXT("Plugin extensions rejected"), NewPluginName(), MakeDescriptor([](FPluginDescriptor& Descriptor) { Descriptor.bIsPluginExtension = true; }));
	ExpectRejected(TEXT("Localization targets rejected"), NewPluginName(), MakeDescriptor([](FPluginDescriptor& Descriptor) { Descriptor.LocalizationTargets.Emplace(); }));
	FString BoundaryName = NewPluginName();
	BoundaryName += FString::ChrN(128 - BoundaryName.Len(), TEXT('A'));
	ExpectRejected(TEXT("First name beyond the boundary rejected"), BoundaryName + TEXT("A"), MakeLeafDescriptor());

	FText Error = FText::FromString(TEXT("Previous error"));
	const TSharedPtr<IPlugin> BoundaryPlugin = FTransientPluginRegistry::Register(BoundaryName, MakeLeafDescriptor(), Error);
	TEST_REQUIRE_TRUE(TEXT("Exactly 128 characters accepted"), BoundaryPlugin.IsValid());
	ON_SCOPE_EXIT
	{
		TEST_ASSERT_TRUE(TEXT("Boundary registration cleaned up"), FTransientPluginRegistry::Unregister(BoundaryPlugin, Error));
	};

	TEST_ASSERT_TRUE(TEXT("Successful registration clears previous error"), Error.IsEmpty());
#else
	MarkSkipped(TEXT("Transient fixture tests require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

void UMTFTransientPlugin_MountedDefinitionCannotBeRemoved::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	const FString Name = NewPluginName();
	FText Error;
	IPluginManager& Manager = IPluginManager::Get();
	TSharedPtr<IPlugin> Plugin = FTransientPluginRegistry::Register(Name, MakeLeafDescriptor(), Error);
	TEST_REQUIRE_TRUE(TEXT("Definition created"), Plugin.IsValid());
	ON_SCOPE_EXIT
	{
		if (Plugin)
		{
			TEST_ASSERT_TRUE(TEXT("Cleanup unmounts definition"), Manager.UnmountExplicitlyLoadedPlugin(Name, &Error));
			TEST_ASSERT_TRUE(TEXT("Cleanup removes definition"), FTransientPluginRegistry::Unregister(Plugin, Error));
		}
	};
	const FString Filename = Plugin->GetDescriptorFileName();
	const TSharedPtr<const FString, ESPMode::ThreadSafe> Snapshot = FTransientPluginRegistry::ReadDescriptor(Filename);

	TEST_REQUIRE_TRUE(TEXT("Normal PluginManager mount succeeds"), Manager.MountExplicitlyLoadedPlugin(Name));
	TEST_ASSERT_TRUE(TEXT("Mount enables the plugin"), Plugin->IsEnabled());
	TEST_ASSERT_TRUE(TEXT("Mount marks the plugin mounted"), Plugin->IsMounted());
	TEST_ASSERT_TRUE(TEXT("Mounted plugin appears in enabled enumeration"), Manager.GetEnabledPlugins().Contains(Plugin.ToSharedRef()));

	TEST_ASSERT_FALSE(TEXT("Mounted registration rejects removal"), FTransientPluginRegistry::Unregister(Plugin, Error));
	TEST_ASSERT_FALSE(TEXT("Busy rejection supplies a diagnostic"), Error.IsEmpty());
	TEST_ASSERT_TRUE(TEXT("Busy rejection preserves exact plugin"), Manager.FindPlugin(Name) == Plugin);
	TEST_ASSERT_TRUE(TEXT("Busy rejection preserves backing"), FTransientPluginRegistry::ReadDescriptor(Filename) == Snapshot);
	TEST_ASSERT_TRUE(TEXT("Busy rejection leaves mount intact"), Plugin->IsMounted() && Plugin->IsEnabled());

	TEST_REQUIRE_TRUE(TEXT("Normal PluginManager unmount succeeds"), Manager.UnmountExplicitlyLoadedPlugin(Name, &Error));
	TEST_ASSERT_FALSE(TEXT("Unmount clears mounted flag"), Plugin->IsMounted());
	TEST_ASSERT_FALSE(TEXT("Unmount clears enabled flag"), Plugin->IsEnabled());
	TEST_ASSERT_TRUE(TEXT("Unmount preserves owned definition"), Manager.FindPlugin(Name) == Plugin);

	TEST_REQUIRE_TRUE(TEXT("Unmounted definition can be removed"), FTransientPluginRegistry::Unregister(Plugin, Error));

	TWeakPtr<IPlugin> WeakPlugin = Plugin;
	Plugin.Reset();
	TEST_ASSERT_FALSE(TEXT("Plugin object reclaimed after final owner"), WeakPlugin.IsValid());
	TEST_ASSERT_FALSE(TEXT("Removed plugin is absent from enabled enumeration"), Manager.GetEnabledPlugins().ContainsByPredicate([&Name](const TSharedRef<IPlugin>& Entry) { return Entry->GetName() == Name; }));
	TEST_ASSERT_FALSE(TEXT("Unregister removes descriptor source"), FTransientPluginRegistry::ReadDescriptor(Filename).IsValid());
	TEST_ASSERT_FALSE(TEXT("Lifecycle creates no descriptor file"), FPaths::FileExists(Filename));
#else
	MarkSkipped(TEXT("Transient fixture tests require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

void UMTFTransientPlugin_StaleInstanceCannotRemoveReplacement::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	const FString Name = NewPluginName();
	FText Error;
	TSharedPtr<IPlugin> Original = FTransientPluginRegistry::Register(Name, MakeLeafDescriptor(), Error);
	TEST_REQUIRE_TRUE(TEXT("Original created"), Original.IsValid());
	ON_SCOPE_EXIT
	{
		if (IPluginManager::Get().FindPlugin(Name) == Original)
		{
			FTransientPluginRegistry::Unregister(Original, Error);
		}
	};

	const FString OriginalFilename = Original->GetDescriptorFileName();
	const TSharedPtr<const FString, ESPMode::ThreadSafe> OriginalSnapshot = FTransientPluginRegistry::ReadDescriptor(OriginalFilename);
	TEST_REQUIRE_TRUE(TEXT("Original removed"), FTransientPluginRegistry::Unregister(Original, Error));

	const FString ReplacementDescriptor = MakeDescriptor([](FPluginDescriptor& Descriptor) { Descriptor.Version = 2; });
	TSharedPtr<IPlugin> Replacement = FTransientPluginRegistry::Register(Name, ReplacementDescriptor, Error);
	TEST_REQUIRE_TRUE(TEXT("Projects replacement created"), Replacement.IsValid());
	ON_SCOPE_EXIT
	{
		TEST_ASSERT_TRUE(TEXT("Replacement cleanup succeeds"), FTransientPluginRegistry::Unregister(Replacement, Error));
	};

	TEST_ASSERT_FALSE(TEXT("Old instance cannot remove replacement"), FTransientPluginRegistry::Unregister(Original, Error));
	TEST_ASSERT_TRUE(TEXT("Replacement remains discoverable"), IPluginManager::Get().FindPlugin(Name) == Replacement);
	TEST_ASSERT_FALSE(TEXT("Replacement has a new descriptor identity"), FPaths::IsSamePath(OriginalFilename, Replacement->GetDescriptorFileName()));
	TEST_ASSERT_FALSE(TEXT("Retired filename cannot resolve replacement bytes"), FTransientPluginRegistry::ReadDescriptor(OriginalFilename).IsValid());
	TEST_ASSERT_FALSE(TEXT("Retired filename cannot mount replacement"), IPluginManager::Get().MountExplicitlyLoadedPlugin_FromFileName(OriginalFilename));

	// If the assertion above catches a regression, still undo the unexpected mount.
	ON_SCOPE_EXIT
	{
		IPluginManager::Get().UnmountExplicitlyLoadedPlugin(Name, &Error);
	};

	TEST_ASSERT_FALSE(TEXT("Stale mount attempt leaves replacement unmounted"), Replacement->IsMounted());

	const TSharedPtr<const FString, ESPMode::ThreadSafe> ReplacementSnapshot = FTransientPluginRegistry::ReadDescriptor(Replacement->GetDescriptorFileName());
	TEST_ASSERT_TRUE(TEXT("Replacement reader sees new bytes"), ReplacementSnapshot && *ReplacementSnapshot == ReplacementDescriptor);
	TEST_ASSERT_TRUE(TEXT("Existing original reader retains old bytes"), OriginalSnapshot && *OriginalSnapshot == MakeLeafDescriptor());
#else
	MarkSkipped(TEXT("Transient fixture tests require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

void UMTFTransientPlugin_WorkerSnapshotSurvivesUnregistration::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	FText Error;
	TSharedPtr<IPlugin> Plugin = FTransientPluginRegistry::Register(NewPluginName(), MakeLeafDescriptor(), Error);
	TEST_REQUIRE_TRUE(TEXT("Definition created"), Plugin.IsValid());
	ON_SCOPE_EXIT
	{
		if (Plugin)
		{
			TEST_ASSERT_TRUE(TEXT("Definition cleanup succeeds"), FTransientPluginRegistry::Unregister(Plugin, Error));
		}
	};
	const FString Filename = Plugin->GetDescriptorFileName();
	struct FReaderContext
	{
		FEventRef Ready;
		FEventRef Resume;
	};
	struct FReaderResult
	{
		bool bOnWorker = false;
		bool bResumed = false;
		bool bRetiredLookupMissing = false;
		TSharedPtr<const FString, ESPMode::ThreadSafe> Snapshot;
	};
	const TSharedRef<FReaderContext, ESPMode::ThreadSafe> Context = MakeShared<FReaderContext, ESPMode::ThreadSafe>();
	// Capture only owned data, so a late completion cannot touch the test object or a dead stack frame.
	TFuture<FReaderResult> Worker = Async(EAsyncExecution::Thread, [Context, Filename]
	{
		FReaderResult Result;
		Result.bOnWorker = !IsInGameThread();
		Result.Snapshot = FTransientPluginRegistry::ReadDescriptor(Filename);
		Context->Ready->Trigger();
		Result.bResumed = Context->Resume->Wait(10000);
		Result.bRetiredLookupMissing = !FTransientPluginRegistry::ReadDescriptor(Filename).IsValid();
		return Result;
	});
	ON_SCOPE_EXIT
	{
		Context->Resume->Trigger();
		TEST_ASSERT_TRUE(TEXT("Reader task drained during cleanup"), Worker.WaitFor(FTimespan::FromSeconds(10)));
	};
	TEST_REQUIRE_TRUE(TEXT("Worker acquired its snapshot before removal"), Context->Ready->Wait(5000));
	TEST_REQUIRE_TRUE(TEXT("Unregister succeeds with a worker reader alive"), FTransientPluginRegistry::Unregister(Plugin, Error));
	Plugin.Reset();
	Context->Resume->Trigger();
	TEST_REQUIRE_TRUE(TEXT("Worker completes after removal"), Worker.WaitFor(FTimespan::FromSeconds(5)));
	FReaderResult Result = MoveTemp(Worker.GetMutable());
	TEST_ASSERT_TRUE(TEXT("Read executed off the game thread"), Result.bOnWorker);
	TEST_ASSERT_TRUE(TEXT("Worker resumed without timing out"), Result.bResumed);
	TEST_ASSERT_TRUE(TEXT("Worker cannot acquire a retired descriptor"), Result.bRetiredLookupMissing);
	TEST_ASSERT_TRUE(TEXT("Worker-held bytes survive removal"), Result.Snapshot && *Result.Snapshot == MakeLeafDescriptor());
	TWeakPtr<const FString, ESPMode::ThreadSafe> WeakSnapshot = Result.Snapshot;
	Result.Snapshot.Reset();
	TEST_ASSERT_FALSE(TEXT("Backing reclaimed after worker and final reader release"), WeakSnapshot.IsValid());
#else
	MarkSkipped(TEXT("Transient fixture tests require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

void UMTFTransientPlugin_DependencyMetadataRoundTrips::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	FText Error;
	const FString ChildName = NewPluginName();
	TSharedPtr<IPlugin> Child = FTransientPluginRegistry::Register(ChildName, MakeLeafDescriptor(), Error);
	TEST_REQUIRE_TRUE(TEXT("Dependency registered"), Child.IsValid());
	ON_SCOPE_EXIT
	{
		TEST_ASSERT_TRUE(TEXT("Dependency cleanup succeeds"), FTransientPluginRegistry::Unregister(Child, Error));
	};
	const FString ParentJson = MakeDescriptorWithDependency(ChildName, true);
	TSharedPtr<IPlugin> Parent = FTransientPluginRegistry::Register(NewPluginName(), ParentJson, Error);
	TEST_REQUIRE_TRUE(TEXT("Parent registered"), Parent.IsValid());
	ON_SCOPE_EXIT
	{
		TEST_ASSERT_TRUE(TEXT("Parent cleanup succeeds"), FTransientPluginRegistry::Unregister(Parent, Error));
	};
	TArray<FPluginReferenceDescriptor> Dependencies;
	TEST_REQUIRE_TRUE(TEXT("Normal PluginManager dependency query succeeds"), IPluginManager::Get().GetPluginDependencies(Parent->GetName(), Dependencies));
	TEST_REQUIRE_TRUE(TEXT("Exactly one dependency returned"), Dependencies.Num() == 1);
	TEST_ASSERT_TRUE(TEXT("Dependency points to the actual child registration"), IPluginManager::Get().FindPlugin(Dependencies[0].Name) == Child);
	TEST_ASSERT_TRUE(TEXT("Dependency is enabled"), Dependencies[0].bEnabled);
	TEST_ASSERT_FALSE(TEXT("Required dependency remains non-optional"), Dependencies[0].bOptional);
	TEST_ASSERT_TRUE(TEXT("Activate survives the descriptor round trip"), Dependencies[0].bActivate);
	Dependencies.Reset();
	TEST_REQUIRE_TRUE(TEXT("Filename dependency query succeeds"), IPluginManager::Get().GetPluginDependencies_FromFileName(Parent->GetDescriptorFileName(), Dependencies));
	TEST_ASSERT_TRUE(TEXT("Filename query returns the same edge"), Dependencies.Num() == 1 && Dependencies[0].Name == ChildName);
	const TSharedPtr<const FString, ESPMode::ThreadSafe> Snapshot = FTransientPluginRegistry::ReadDescriptor(Parent->GetDescriptorFileName());
	TEST_ASSERT_TRUE(TEXT("Custom Activate metadata round-trips without loss"), Snapshot && *Snapshot == ParentJson);
	TEST_ASSERT_FALSE(TEXT("Defining the graph does not mount the parent"), Parent->IsMounted());
	TEST_ASSERT_FALSE(TEXT("Defining the graph does not mount the child"), Child->IsMounted());
#else
	MarkSkipped(TEXT("Transient fixture tests require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

void UMTFTransientPlugin_AdditionalFieldsPreserveJsonTypes::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	TSharedRef<FJsonObject> PerPlatform = MakeShared<FJsonObject>();
	PerPlatform->SetBoolField(TEXT("Windows"), true);

	const FString DescriptorJson = MakeDescriptor([](FPluginDescriptor&) {}, {
		{ TEXT("Sealed"), MakeShared<FJsonValueBoolean>(true) },
		{ TEXT("ReleaseVersion"), MakeShared<FJsonValueNumber>(43) },
		{ TEXT("PerPlatformUpload"), MakeShared<FJsonValueObject>(PerPlatform) } });

	FPluginDescriptor Reread;
	FText ReadError;
	const bool bReread = Reread.Read(DescriptorJson, ReadError);
	TEST_REQUIRE_TRUE(*(TEXT("Merged descriptor still reads: ") + ReadError.ToString()), bReread);
	TEST_ASSERT_TRUE(TEXT("Merging leaves the typed descriptor fields intact"), Reread.bExplicitlyLoaded && !Reread.bCanContainContent);

	TSharedPtr<FJsonObject> Object;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(DescriptorJson);
	TEST_REQUIRE_TRUE(TEXT("Merged descriptor parses as JSON"), FJsonSerializer::Deserialize(Reader, Object) && Object.IsValid());

	// Typed getters coerce a quoted "true", so the emitted type itself is what has to be asserted.
	const TSharedPtr<FJsonValue> Sealed = Object->TryGetField(TEXT("Sealed"));
	TEST_ASSERT_TRUE(TEXT("A bool is emitted as a JSON bool"), Sealed.IsValid() && Sealed->Type == EJson::Boolean);

	const TSharedPtr<FJsonValue> ReleaseVersion = Object->TryGetField(TEXT("ReleaseVersion"));
	TEST_ASSERT_TRUE(TEXT("A number is emitted as a JSON number"), ReleaseVersion.IsValid() && ReleaseVersion->Type == EJson::Number);

	const TSharedPtr<FJsonValue> Nested = Object->TryGetField(TEXT("PerPlatformUpload"));
	TEST_REQUIRE_TRUE(TEXT("An object is emitted as a JSON object"), Nested.IsValid() && Nested->Type == EJson::Object);
	bool bWindows = false;
	TEST_ASSERT_TRUE(TEXT("Nested object members survive the merge"), Nested->AsObject()->TryGetBoolField(TEXT("Windows"), bWindows) && bWindows);
#else
	MarkSkipped(TEXT("Transient fixture tests require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

void UMTFTransientPlugin_DescriptorPathMatchesDiscovery::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	// Compared against a discovered plugin rather than asserting a literal form, so this tracks whatever
	// discovery does. A mismatch gives one plugin two spellings, which breaks anything matching on its path.
	TSharedPtr<IPlugin> Discovered = IPluginManager::Get().FindPlugin(TEXT("ProjectsModuleTests"));
	TEST_REQUIRE_TRUE(TEXT("A discovered plugin is available to compare against"), Discovered.IsValid());

	FText Error;
	// Registered as the same type as the plugin it is compared against, so the two roots are the same one.
	TSharedPtr<IPlugin> Plugin = FTransientPluginRegistry::Register(NewPluginName(), MakeLeafDescriptor(), Error, Discovered->GetType());
	TEST_REQUIRE_TRUE(*(TEXT("Register succeeds: ") + Error.ToString()), Plugin.IsValid());
	ON_SCOPE_EXIT
	{
		TEST_ASSERT_TRUE(TEXT("Cleanup unregisters the fixture"), FTransientPluginRegistry::Unregister(Plugin, Error));
	};

	TEST_ASSERT_EQUAL_INT(TEXT("A registration spells its descriptor path the way discovery spells a real one"),
		FPaths::IsRelative(Plugin->GetDescriptorFileName()) ? 1 : 0,
		FPaths::IsRelative(Discovered->GetDescriptorFileName()) ? 1 : 0);
#else
	MarkSkipped(TEXT("Transient plugin tests require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

void UMTFTransientPlugin_RegistrationOutlivesPluginListRemoval::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	const FString Name = NewPluginName();
	FText Error;
	TSharedPtr<IPlugin> Plugin = FTransientPluginRegistry::Register(Name, MakeLeafDescriptor(), Error);
	TEST_REQUIRE_TRUE(*(TEXT("Register succeeds: ") + Error.ToString()), Plugin.IsValid());

	TEST_REQUIRE_TRUE(TEXT("Ordinary removal takes it out of the plugin list"), IPluginManager::Get().RemoveFromPluginsList(Plugin->GetDescriptorFileName(), &Error));
	TEST_REQUIRE_FALSE(TEXT("Plugin list no longer holds it"), IPluginManager::Get().FindPlugin(Name).IsValid());

	const FString Filename = Plugin->GetDescriptorFileName();
	TEST_ASSERT_TRUE(TEXT("Removal from the plugin list does not retire the registration"), FTransientPluginRegistry::ReadDescriptor(Filename).IsValid());

	TEST_REQUIRE_TRUE(TEXT("Owner can still retire a registration absent from the plugin list"), FTransientPluginRegistry::Unregister(Plugin, Error));
	Plugin.Reset();

	TEST_ASSERT_FALSE(TEXT("Retiring it releases the backing"), FTransientPluginRegistry::ReadDescriptor(Filename).IsValid());

	TSharedPtr<IPlugin> Reused = FTransientPluginRegistry::Register(Name, MakeLeafDescriptor(), Error);
	ON_SCOPE_EXIT
	{
		if (Reused)
		{
			TEST_ASSERT_TRUE(TEXT("Cleanup unregisters the reused name"), FTransientPluginRegistry::Unregister(Reused, Error));
		}
	};
	TEST_ASSERT_TRUE(*(TEXT("Retiring releases the name for reuse: ") + Error.ToString()), Reused.IsValid());
#else
	MarkSkipped(TEXT("Transient fixture tests require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

void UMTFTransientPlugin_LeavesNothingOnDisk::RunTest_Implementation(UModularTestSuite* Suite)
{
#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
	// Mount and unmount really happened, so anything that writes a descriptor would have left a trace.
	const FString Name = NewPluginName();
	FText Error;
	TSharedPtr<IPlugin> Plugin = FTransientPluginRegistry::Register(Name, MakeLeafDescriptor(), Error);
	TEST_REQUIRE_TRUE(*(TEXT("Register succeeds: ") + Error.ToString()), Plugin.IsValid());

	const FString Filename = Plugin->GetDescriptorFileName();
	TEST_REQUIRE_TRUE(TEXT("Mount succeeds"), IPluginManager::Get().MountExplicitlyLoadedPlugin(Name));
	TEST_REQUIRE_TRUE(TEXT("Unmount succeeds"), IPluginManager::Get().UnmountExplicitlyLoadedPlugin(Name, &Error));
	TEST_REQUIRE_TRUE(TEXT("Retire succeeds"), FTransientPluginRegistry::Unregister(Plugin, Error));
	Plugin.Reset();

	TEST_ASSERT_FALSE(TEXT("No descriptor was written"), FPaths::FileExists(Filename));
	TEST_ASSERT_FALSE(TEXT("No generation directory was created"), FPaths::DirectoryExists(FPaths::GetPath(Filename)));

	// The reserved namespace must be empty under every root a fixture can be given.
	for (const FString& Root : { FPaths::ProjectPluginsDir(), FPaths::EnginePluginsDir(), FPaths::ProjectModsDir() })
	{
		TArray<FString> Found;
		IFileManager::Get().FindFiles(Found, *(Root / TEXT("__TransientTest_*")), false, true);
		IFileManager::Get().FindFiles(Found, *(Root / TEXT("GameFeatures") / TEXT("__TransientTest_*")), false, true);
		TEST_ASSERT_TRUE(*FString::Printf(TEXT("No fixture directories left under %s"), *Root), Found.IsEmpty());
	}
#else
	MarkSkipped(TEXT("Transient fixture tests require WITH_DEV_AUTOMATION_TESTS and a non-Shipping build."));
#endif
}

IMPLEMENT_MODULE(FDefaultModuleImpl, ProjectsModuleTests)
