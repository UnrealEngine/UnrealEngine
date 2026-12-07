// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetOperations/NiagaraVersionAssetOperations.h"

#include "Internationalization/Text.h"
#include "NiagaraEmitter.h"
#include "NiagaraScript.h"
#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "NiagaraVersionAssetOperations"

namespace UE::Niagara::AssetOperations::VersionAssetOperationsPrivate
{
	const FNiagaraVersionedObject* AsVersioned(const UObject& Asset)
	{
		if (const UNiagaraEmitter* Emitter = Cast<UNiagaraEmitter>(&Asset))
		{
			return Emitter;
		}
		return Cast<UNiagaraScript>(&Asset);
	}

	FNiagaraVersionedObject* AsVersioned(UObject& Asset)
	{
		return const_cast<FNiagaraVersionedObject*>(AsVersioned(static_cast<const UObject&>(Asset)));
	}

	FText DescribeVersion(int32 Major, int32 Minor)
	{
		return FText::FromString(FString::Printf(TEXT("%d.%d"), Major, Minor));
	}

	/** The versioned asset, if Asset is one with versioning on, or null with OutReason set. */
	const FNiagaraVersionedObject* FindVersionedWithVersioning(const UObject& Asset, FText& OutReason)
	{
		const FNiagaraVersionedObject* Versioned = AsVersioned(Asset);
		if (Versioned == nullptr)
		{
			OutReason = FText::Format(LOCTEXT("NotVersionedAsset", "'{0}' is not an emitter or script, so it has no versions."), FText::FromString(Asset.GetPathName()));
			return nullptr;
		}
		if (!Versioned->IsVersioningEnabled())
		{
			OutReason = FText::Format(LOCTEXT("VersioningOff", "'{0}' does not have versioning enabled."), FText::FromString(Asset.GetName()));
			return nullptr;
		}
		return Versioned;
	}

	/** Version's number in the asset, or null with OutReason set when the asset has no such version. */
	const FNiagaraAssetVersion* FindVersion(const UObject& Asset, const FNiagaraVersionedObject& Versioned, const FGuid& Version, FText& OutReason)
	{
		const FNiagaraAssetVersion* Found = Versioned.FindVersionData(Version);
		if (Found == nullptr)
		{
			OutReason = FText::Format(LOCTEXT("UnknownVersion", "'{0}' has no version {1}."), FText::FromString(Asset.GetName()), FText::FromString(Version.ToString(EGuidFormats::DigitsWithHyphens)));
		}
		return Found;
	}
}

namespace UE::Niagara::AssetOperations
{

bool CanEnableVersioning(const UObject& Asset, FText& OutReason)
{
	const FNiagaraVersionedObject* Versioned = VersionAssetOperationsPrivate::AsVersioned(Asset);
	if (Versioned == nullptr)
	{
		OutReason = FText::Format(LOCTEXT("NotVersionedAsset", "'{0}' is not an emitter or script, so it has no versions."), FText::FromString(Asset.GetPathName()));
		return false;
	}
	if (Versioned->IsVersioningEnabled())
	{
		OutReason = FText::Format(LOCTEXT("VersioningOn", "'{0}' already has versioning enabled."), FText::FromString(Asset.GetName()));
		return false;
	}
	return true;
}

bool EnableVersioning(UObject& Asset, bool bShouldTransact)
{
	FText Reason;
	if (!CanEnableVersioning(Asset, Reason))
	{
		return false;
	}
	const FScopedTransaction Transaction(LOCTEXT("EnableVersioning", "Enable versioning"), bShouldTransact);
	VersionAssetOperationsPrivate::AsVersioned(Asset)->EnableVersioning();
	return true;
}

bool CanAddVersion(const UObject& Asset, int32 Major, int32 Minor, FText& OutReason)
{
	const FNiagaraVersionedObject* Versioned = VersionAssetOperationsPrivate::FindVersionedWithVersioning(Asset, OutReason);
	if (Versioned == nullptr)
	{
		return false;
	}
	if (Major < 1 || Minor < 0 || (Major == 1 && Minor == 0))
	{
		OutReason = FText::Format(LOCTEXT("InvalidVersionNumber", "{0} is not a version to add; a version is above 1.0, with a major version of at least 1."), VersionAssetOperationsPrivate::DescribeVersion(Major, Minor));
		return false;
	}
	if (Versioned->GetAllAvailableVersions().ContainsByPredicate([Major, Minor](const FNiagaraAssetVersion& Existing) { return Existing.MajorVersion == Major && Existing.MinorVersion == Minor; }))
	{
		OutReason = FText::Format(LOCTEXT("VersionExists", "'{0}' already has version {1}."), FText::FromString(Asset.GetName()), VersionAssetOperationsPrivate::DescribeVersion(Major, Minor));
		return false;
	}
	return true;
}

FGuid AddVersion(UObject& Asset, int32 Major, int32 Minor, bool bShouldTransact)
{
	FText Reason;
	if (!CanAddVersion(Asset, Major, Minor, Reason))
	{
		return FGuid();
	}
	const FScopedTransaction Transaction(Major > VersionAssetOperationsPrivate::AsVersioned(Asset)->GetAllAvailableVersions().Last().MajorVersion ? LOCTEXT("AddMajorVersion", "Add major version") : LOCTEXT("AddMinorVersion", "Add minor version"), bShouldTransact);
	return VersionAssetOperationsPrivate::AsVersioned(Asset)->AddNewVersion(Major, Minor);
}

bool CanExposeVersion(const UObject& Asset, const FGuid& Version, FText& OutReason)
{
	const FNiagaraVersionedObject* Versioned = VersionAssetOperationsPrivate::FindVersionedWithVersioning(Asset, OutReason);
	const FNiagaraAssetVersion* Found = Versioned != nullptr ? VersionAssetOperationsPrivate::FindVersion(Asset, *Versioned, Version, OutReason) : nullptr;
	if (Found == nullptr)
	{
		return false;
	}
	if (Versioned->GetExposedVersion().VersionGuid == Version)
	{
		OutReason = FText::Format(LOCTEXT("AlreadyExposed", "Version {0} of '{1}' is already the exposed one."), VersionAssetOperationsPrivate::DescribeVersion(Found->MajorVersion, Found->MinorVersion), FText::FromString(Asset.GetName()));
		return false;
	}
	return true;
}

bool ExposeVersion(UObject& Asset, const FGuid& Version, bool bShouldTransact)
{
	FText Reason;
	if (!CanExposeVersion(Asset, Version, Reason))
	{
		return false;
	}
	const FScopedTransaction Transaction(LOCTEXT("ExposeVersion", "Expose version"), bShouldTransact);
	VersionAssetOperationsPrivate::AsVersioned(Asset)->ExposeVersion(Version);
	return true;
}

bool CanDeleteVersion(const UObject& Asset, const FGuid& Version, FText& OutReason)
{
	const FNiagaraVersionedObject* Versioned = VersionAssetOperationsPrivate::FindVersionedWithVersioning(Asset, OutReason);
	const FNiagaraAssetVersion* Found = Versioned != nullptr ? VersionAssetOperationsPrivate::FindVersion(Asset, *Versioned, Version, OutReason) : nullptr;
	if (Found == nullptr)
	{
		return false;
	}
	if (Versioned->GetExposedVersion().VersionGuid == Version || (Found->MajorVersion == 1 && Found->MinorVersion == 0))
	{
		OutReason = FText::Format(LOCTEXT("CannotDeleteVersion", "Version {0} of '{1}' is the exposed one or 1.0, which cannot be deleted; expose another version first, or keep 1.0."), VersionAssetOperationsPrivate::DescribeVersion(Found->MajorVersion, Found->MinorVersion), FText::FromString(Asset.GetName()));
		return false;
	}
	return true;
}

bool DeleteVersion(UObject& Asset, const FGuid& Version, bool bShouldTransact)
{
	FText Reason;
	if (!CanDeleteVersion(Asset, Version, Reason))
	{
		return false;
	}
	const FScopedTransaction Transaction(LOCTEXT("DeleteVersion", "Delete version"), bShouldTransact);
	VersionAssetOperationsPrivate::AsVersioned(Asset)->DeleteVersion(Version);
	return true;
}

}

#undef LOCTEXT_NAMESPACE
