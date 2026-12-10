// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class ISolIdeSourceProject;
struct ISolarisIdeDiagnostics;

// The kind of edit a scenario applies to a project's edit-target package.
//   NonApi - changes the target's source without touching its public interface (only the target should rebuild).
//   Api    - adds a public definition, changing the target's digest (the target and its dependents rebuild).
// Nonce makes each applied edit unique so a repeated scenario keeps changing the source fingerprint.
enum class EBenchEditKind : uint8
{
	None,
	NonApi,
	Api,
};

struct FBenchEdit
{
	EBenchEditKind Kind = EBenchEditKind::None;
	int32 Nonce = 1;
};

/**
 * A project the harness can benchmark: the synthetic generated project, a captured bundle, or a real project opened
 * in-process. The runner drives every project through the same scenarios via this interface, so it never needs
 * to know which kind it is building.
 */
class IBenchmarkProject
{
public:
	virtual ~IBenchmarkProject() = default;

	virtual const FString& GetName() const = 0;

	// Produces a compilable source project with Edit applied to the edit-target package. Returns unset on failure.
	AUTORTFM_DISABLE virtual TOptional<TSharedRef<ISolIdeSourceProject>> CreateSourceProject(const FBenchEdit& Edit, const TSharedRef<ISolarisIdeDiagnostics>& Diagnostics) const = 0;

	// The package scenarios edit. Its source dependents define the allowed rebuild band for API edits.
	virtual FName GetEditTargetName() const = 0;

	// Packages compiled from source. A cold build rebuilds exactly this set; external (digest) packages never compile.
	virtual const TSet<FName>& GetSourcePackageNames() const = 0;

	// Source packages that transitively depend on the edit target (excludes the target itself).
	virtual const TSet<FName>& GetEditTargetDependents() const = 0;

	virtual int32 GetPackageCount() const = 0;
	virtual int32 GetFunctionCount() const = 0;
	virtual int32 GetAssetCount() const = 0;
};
