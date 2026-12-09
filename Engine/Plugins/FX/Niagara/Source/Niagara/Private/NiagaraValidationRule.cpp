// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraValidationRule.h"

#include "Interfaces/IPluginManager.h"
#include "Misc/PackageName.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraValidationRule)

namespace NiagaraValidationRulePrivate
{

static bool GUEFNMode = false;
static FAutoConsoleVariableRef CVarUEFNMode(
	TEXT("fx.Niagara.Validation.UEFNMode"),
	GUEFNMode,
	TEXT("Allows rules to permute behavior based on being inside UEFN or not, as not all rules are relevant to UEFN."),
	ECVF_Default
);

static bool GContentScopeEnabled = true;
static FAutoConsoleVariableRef CVarContentScopeEnabled(
	TEXT("fx.Niagara.Validation.ContentScopeEnabled"),
	GContentScopeEnabled,
	TEXT("When enabled each rule honors its content scope, which by default excludes engine and engine plugin assets. Disable to run every rule against all content."),
	ECVF_Default
);

} //namespace NiagaraValidationRulePrivate

#if WITH_EDITOR
void UNiagaraValidationRule::CheckValidity(const FNiagaraValidationContext& Context, TArray<FNiagaraValidationResult>& Results) const
{
}
#endif

bool UNiagaraValidationRule::ShouldRun(FName SourcePackageName) const
{
	using namespace NiagaraValidationRulePrivate;

	if (IsEnabled() == false)
	{
		return false;
	}
	if (GContentScopeEnabled && Scope == ENiagaraValidationScope::ProjectContentOnly && IsEngineContent(SourcePackageName))
	{
		return false;
	}
	return true;
}

bool UNiagaraValidationRule::IsEngineContent(FName PackageName)
{
	// An unset or transient package means the caller could not tell us where the asset came from, so run the rule rather than silently skipping it
	if (PackageName.IsNone() || PackageName == NAME_EngineTransient)
	{
		return false;
	}
	const FString PackageNameString = PackageName.ToString();
	if (FPackageName::GetPackageMountPoint(PackageNameString) == NAME_Engine)
	{
		return true;
	}
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPluginFromPath(PackageNameString);
	return Plugin.IsValid() && Plugin->GetLoadedFrom() == EPluginLoadedFrom::Engine;
}

bool UNiagaraValidationRule::IsUEFNMode()
{
	using namespace NiagaraValidationRulePrivate;

	return GUEFNMode;
}
