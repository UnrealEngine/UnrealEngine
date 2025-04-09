// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISourceControlModule.h"
#include "Misc/PackageName.h"
#include "Tools/NavigationTool/NavigationToolItemType.h"
#include "UObject/Package.h"

struct FSlateBrush;

namespace UE::Sequencer::NavigationTool
{

enum class EItemRevisionControlState
{
	None                      = 0,
	SourceControlled          = 1 << 0,
	PartiallySourceControlled = 1 << 1,
};
ENUM_CLASS_FLAGS(EItemRevisionControlState)

class SEQUENCER_API IRevisionControlExtension : public INavigationToolItemTypeCastable
{
public:
	UE_NAVIGATIONTOOL_INHERITS(IRevisionControlExtension, INavigationToolItemTypeCastable)

	IRevisionControlExtension(const UObject* const InObject)
	{
		QueueRevisionControlStatusUpdate(InObject);
	}

	virtual EItemRevisionControlState GetRevisionControlState() const = 0;

	virtual const FSlateBrush* GetRevisionControlStatusIcon() const = 0;

	virtual FText GetRevisionControlStatusText() const = 0;

	static void QueueRevisionControlStatusUpdate(const UObject* const InObject)
	{
		if (!IsValid(InObject))
		{
			return;
		}

		UPackage* const InPackage = InObject->GetPackage();
		if (!IsValid(InPackage))
		{
			return;
		}

		const FString PackageFilename = FPackageName::LongPackageNameToFilename(InPackage->GetName()
			, FPackageName::GetAssetPackageExtension());
		ISourceControlModule::Get().QueueStatusUpdate(PackageFilename);
	}
};

}
