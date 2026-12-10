// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ModularTest.h"
#include "MTF_TransientPluginTests.generated.h"

/** Shared availability gate; the registry is only present in development-test builds. */
UCLASS(Abstract)
class UMTFTransientPluginTest : public UModularTest
{
	GENERATED_BODY()
public:
	virtual bool ShouldSkip_Implementation(FString& OutReason) const override;
};

/** Discovery, immutable backing, refresh and explicit removal without fixture files. */
UCLASS()
class UMTFTransientPlugin_DefinitionLifetime : public UMTFTransientPluginTest
{
	GENERATED_BODY()
public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Invalid/content-bearing definitions fail without publishing partial state. */
UCLASS()
class UMTFTransientPlugin_RejectsUnsupportedDefinition : public UMTFTransientPluginTest
{
	GENERATED_BODY()
public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** A stale instance cannot unregister a newer same-name Projects registration. */
UCLASS()
class UMTFTransientPlugin_StaleInstanceCannotRemoveReplacement : public UMTFTransientPluginTest
{
	GENERATED_BODY()
public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Normal mount/unmount preserves definition ownership; busy removal is non-mutating. */
UCLASS()
class UMTFTransientPlugin_MountedDefinitionCannotBeRemoved : public UMTFTransientPluginTest
{
	GENERATED_BODY()
public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** A registration survives ordinary removal from the plugin list and frees its name only when retired. */
UCLASS()
class UMTFTransientPlugin_RegistrationOutlivesPluginListRemoval : public UMTFTransientPluginTest
{
	GENERATED_BODY()
public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** A full mount/unmount/retire cycle writes nothing to disk and leaves the reserved namespace empty. */
UCLASS()
class UMTFTransientPlugin_LeavesNothingOnDisk : public UMTFTransientPluginTest
{
	GENERATED_BODY()
public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** A worker-held snapshot survives owner removal without permitting new retired-path reads. */
UCLASS()
class UMTFTransientPlugin_WorkerSnapshotSurvivesUnregistration : public UMTFTransientPluginTest
{
	GENERATED_BODY()
public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Additional descriptor fields are emitted with their real JSON types, not as quoted strings. */
UCLASS()
class UMTFTransientPlugin_AdditionalFieldsPreserveJsonTypes : public UMTFTransientPluginTest
{
	GENERATED_BODY()
public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** A registration records its descriptor path the same way plugin discovery records a real one. */
UCLASS()
class UMTFTransientPlugin_DescriptorPathMatchesDiscovery : public UMTFTransientPluginTest
{
	GENERATED_BODY()
public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

/** Real dependency descriptors preserve names/flags and custom JSON, not GFP activation. */
UCLASS()
class UMTFTransientPlugin_DependencyMetadataRoundTrips : public UMTFTransientPluginTest
{
	GENERATED_BODY()
public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};
