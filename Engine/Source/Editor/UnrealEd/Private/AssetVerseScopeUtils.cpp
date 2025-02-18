// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetVerseScopeUtils.h"

#include "AssetRegistry/AssetData.h"
#include "UObject/Package.h"

bool FAssetVerseScopeUtils::IsPublic(const UObject* InObject)
{
	return InObject->GetPackage()->IsExternallyReferenceable();
}

bool FAssetVerseScopeUtils::IsPublic(const FAssetData& InAssetData)
{
	return InAssetData.HasAnyPackageFlags(PKG_NotExternallyReferenceable);
}

bool FAssetVerseScopeUtils::SetPublic(const UObject* InObject, const bool bPublic)
{
	UPackage* Package = InObject->GetPackage();

	bool bModified = false;

	if (Package->IsVerseScopeEpicInternal())
	{
		Package->Modify();
		Package->SetIsVerseScopeEpicInternal(false);
		bModified = true;
	}

	if (Package->IsExternallyReferenceable() != bPublic)
	{
		Package->Modify();
		Package->SetIsExternallyReferenceable(bPublic);
		bModified = true;
	}

	return bModified;
}

bool FAssetVerseScopeUtils::IsEpicInternal(const UObject* InObject)
{
	return InObject->GetPackage()->IsVerseScopeEpicInternal();
}

bool FAssetVerseScopeUtils::IsEpicInternal(const FAssetData& InAssetData)
{
	return InAssetData.HasAnyPackageFlags(PKG_VerseScopeEpicInternal);
}

bool FAssetVerseScopeUtils::SetEpicInternal(const UObject* InObject, const bool bInternal)
{
	UPackage* Package = InObject->GetPackage();

	bool bModified = false;

	if (Package->IsExternallyReferenceable())
	{
		Package->Modify();
		Package->SetIsExternallyReferenceable(false);
		bModified = true;
	}

	if (Package->IsVerseScopeEpicInternal() != bInternal)
	{
		Package->Modify();
		Package->SetIsVerseScopeEpicInternal(bInternal);
		bModified = true;
	}

	return bModified;
}