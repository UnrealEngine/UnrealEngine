// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diff/NiagaraDiffWindowUtilities.h"

#include "Framework/Application/SlateApplication.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/SWindow.h"

#define LOCTEXT_NAMESPACE "NiagaraDiffWindowUtilities"

namespace UE::Niagara::Diff
{
	FText GetRevisionText(const FRevisionInfo& Revision)
	{
		if (Revision.Changelist != INDEX_NONE)
		{
			return FText::Format(LOCTEXT("ChangelistRevision", "CL {0}"), Revision.Changelist);
		}
		if (Revision.Revision.EndsWith(FPackageName::GetAssetPackageExtension()))
		{
			return FText::FromString(Revision.Revision);
		}
		if (!Revision.Revision.IsEmpty())
		{
			return FText::Format(LOCTEXT("NamedRevision", "Revision {0}"), FText::FromString(Revision.Revision));
		}
		return LOCTEXT("LocalRevision", "Local");
	}

	FText GetAssetDisplayText(const UObject& Asset)
	{
		const bool bIsTemp = FPackageName::IsTempPackage(Asset.GetPackage()->GetName());
		return FText::FromString(bIsTemp ? Asset.GetName() : Asset.GetPathName());
	}

	UObject* MakeIsolatedObjectCopy(UObject& Asset)
	{
		if (FPackageName::IsTempPackage(Asset.GetPackage()->GetName()))
		{
			return &Asset;
		}
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraDiff/%s_%s"), *Asset.GetName(), *FGuid::NewGuid().ToString()));
		// Not standalone, so the copy is collected once the window releases it.
		return StaticDuplicateObject(&Asset, Package, Asset.GetFName(), RF_AllFlags & ~RF_Standalone);
	}

	bool CanDiffAgainstSaved(const UObject& Asset)
	{
		const FString PackageName = Asset.GetPackage()->GetName();
		return !FPackageName::IsTempPackage(PackageName) && FPackageName::DoesPackageExist(PackageName);
	}

	FRevisionInfo MakeSavedRevision(const UObject& Asset)
	{
		FRevisionInfo SavedRevision = FRevisionInfo::InvalidRevision();
		SavedRevision.Revision = FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(Asset.GetPackage()->GetName(), FPackageName::GetAssetPackageExtension()));
		return SavedRevision;
	}

	void ShowDiffWindow(const TSharedRef<SWindow>& Window)
	{
		const TSharedPtr<SWindow> ActiveModal = FSlateApplication::Get().GetActiveModalWindow();
		if (ActiveModal.IsValid())
		{
			FSlateApplication::Get().AddWindowAsNativeChild(Window, ActiveModal.ToSharedRef());
		}
		else
		{
			FSlateApplication::Get().AddWindow(Window);
		}
	}
}

#undef LOCTEXT_NAMESPACE
