// Copyright Epic Games, Inc. All Rights Reserved.

#include "Views/Details/Media/DisplayClusterConfiguratorMediaUtils.h"

#include "IDisplayClusterModularFeatureMediaInitializer.h"
#include "Features/IModularFeatures.h"

#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"


FDisplayClusterConfiguratorMediaUtils& FDisplayClusterConfiguratorMediaUtils::Get()
{
	static FDisplayClusterConfiguratorMediaUtils Instance;
	return Instance;
}

FDisplayClusterConfiguratorMediaUtils::FDisplayClusterConfiguratorMediaUtils()
{
	// Obtain media initializer modular features once. We don't expect any of them to be loaded dynamically in runtime.
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	ModularFeatures.LockModularFeatureList();
	MediaInitializers = ModularFeatures.GetModularFeatureImplementations<IDisplayClusterModularFeatureMediaInitializer>(IDisplayClusterModularFeatureMediaInitializer::ModularFeatureName);
	ModularFeatures.UnlockModularFeatureList();
}

bool FDisplayClusterConfiguratorMediaUtils::IsMediaObjectSupported(const UObject* InMediaObject) const
{
	return MediaInitializers.ContainsByPredicate([InMediaObject](IDisplayClusterModularFeatureMediaInitializer* Initializer)
		{
			return Initializer ? Initializer->IsMediaObjectSupported(InMediaObject) : false;
		});
}

bool FDisplayClusterConfiguratorMediaUtils::AreMediaObjectsCompatible(const UObject* InMediaSource, const UObject* InMediaOutput) const
{
	return MediaInitializers.ContainsByPredicate([InMediaSource, InMediaOutput](IDisplayClusterModularFeatureMediaInitializer* Initializer)
		{
			return Initializer ? Initializer->AreMediaObjectsCompatible(InMediaSource, InMediaOutput) : false;
		});
}

bool FDisplayClusterConfiguratorMediaUtils::GetMediaPropagationTypes(const UObject* InMediaSource, const UObject* InMediaOutput, EMediaStreamPropagationType& OutPropagationTypes) const
{
	for (IDisplayClusterModularFeatureMediaInitializer* Initializer : MediaInitializers)
	{
		if (Initializer && Initializer->GetSupportedMediaPropagationTypes(InMediaSource, InMediaOutput, OutPropagationTypes))
		{
			return true;
		}
	}

	return false;
}

bool FDisplayClusterConfiguratorMediaUtils::InitializeMediaObjectForFullFrame(UObject* InMediaObject, const FMediaObjectOwnerInfo& InOwnerInfo) const
{
	for (IDisplayClusterModularFeatureMediaInitializer* Initializer : MediaInitializers)
	{
		if (Initializer && Initializer->IsMediaObjectSupported(InMediaObject))
		{
			Initializer->InitializeMediaObjectForFullFrame(InMediaObject, InOwnerInfo);
			return true;
		}
	}

	return false;
}

FMediaObjectOwnerInfo FDisplayClusterConfiguratorMediaUtils::GetBloomMapOwnerInfo(const FString& InCameraName, uint8 InCameraIndex)
{
	// Map nodes and render nodes share one name per map, so their media objects pair up. Shared Memory Media stays on its
	// host, which pairs each host's map node with that host's render nodes; a network stream goes from one map node to all.
	// Each camera's map gets a name and stream of its own, apart from the ViewPoint's map and the camera's other media.
	FMediaObjectOwnerInfo OwnerInfo;
	OwnerInfo.OwnerType = FMediaObjectOwnerInfo::EMediaObjectOwnerType::BloomMap;
	if (InCameraName.IsEmpty())
	{
		OwnerInfo.OwnerName = TEXT("BloomMap");
		OwnerInfo.OwnerUniqueIdx = 0;
	}
	else
	{
		OwnerInfo.OwnerName = FString::Printf(TEXT("BloomMap_%s"), *InCameraName);
		OwnerInfo.OwnerUniqueIdx = static_cast<uint8>(FMath::Min(InCameraIndex + 1, static_cast<int32>(TNumericLimits<uint8>::Max())));
	}
	return OwnerInfo;
}

TSharedRef<SWidget> FDisplayClusterConfiguratorMediaUtils::MakeMediaClassPicker(UClass* InBaseClass, const FOnClassPicked& InOnClassPicked)
{
	class FMediaTypeFilter final : public IClassViewerFilter
	{
	public:
		explicit FMediaTypeFilter(UClass* InRequiredBaseClass)
			: RequiredBaseClass(InRequiredBaseClass)
		{ }

		virtual bool IsClassAllowed(const FClassViewerInitializationOptions& InInitOptions, const UClass* InClass, TSharedRef<FClassViewerFilterFuncs> InFilterFuncs) override
		{
			static const EClassFlags FilterFlags = EClassFlags::CLASS_Abstract | EClassFlags::CLASS_Deprecated | EClassFlags::CLASS_Hidden | EClassFlags::CLASS_HideDropDown;
			return InClass && !InClass->HasAnyClassFlags(FilterFlags) && (RequiredBaseClass ? InClass->IsChildOf(RequiredBaseClass) : true);
		}

		virtual bool IsUnloadedClassAllowed(const FClassViewerInitializationOptions& InInitOptions, const TSharedRef<const IUnloadedBlueprintData> InUnloadedClassData, TSharedRef<FClassViewerFilterFuncs> InFilterFuncs) override
		{
			return false;
		}

	private:
		/** Classes must have this base class to pass the filter. */
		UClass* RequiredBaseClass = nullptr;
	};

	FClassViewerModule& ClassViewerModule = FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer");

	FClassViewerInitializationOptions Options;
	Options.Mode = EClassViewerMode::ClassPicker;
	Options.NameTypeToDisplay = EClassViewerNameTypeToDisplay::DisplayName;
	Options.bShowNoneOption = true;
	Options.bIsActorsOnly = false;
	Options.bShowUnloadedBlueprints = false;
	Options.ClassFilters.Add(MakeShared<FMediaTypeFilter>(InBaseClass));

	return SNew(SBox)
		[
			ClassViewerModule.CreateClassViewer(Options, InOnClassPicked)
		];
}

TSharedRef<SWidget> FDisplayClusterConfiguratorMediaUtils::MakeClusterNodePicker(const TSet<FString>& InNodes, TSet<FString>& InOutSelection)
{
	TSharedRef<SVerticalBox> NodePicker = SNew(SVerticalBox);

	for (const FString& NodeId : InNodes)
	{
		NodePicker->AddSlot()
			.AutoHeight()
			.Padding(3)
			[
				SNew(SCheckBox)
				.Padding(5)
				.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
				.CheckBoxContentUsesAutoWidth(true)
				.IsChecked_Lambda([NodeId, &InOutSelection]()
					{
						return InOutSelection.Contains(NodeId) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
				.OnCheckStateChanged_Lambda([NodeId, &InOutSelection](ECheckBoxState NewState)
					{
						if (NewState == ECheckBoxState::Checked)
						{
							InOutSelection.Add(NodeId);
						}
						else
						{
							InOutSelection.Remove(NodeId);
						}
					})
				.Content()
				[
					SNew(STextBlock)
					.Text(FText::FromString(NodeId))
					.AutoWrapText(true)
				]
			];
	}

	return NodePicker;
}
