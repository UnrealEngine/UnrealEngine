// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "IDetailCustomization.h"
#include "Input/Reply.h"

struct FAssetData;
class IDetailLayoutBuilder;
class UAnimGenOfflineGeneratorSection;
class ISequencer;
class USkeleton;

namespace UE::AnimGenOffline
{
	class FAnimGenOfflineGeneratorSectionDetails final : public IDetailCustomization
	{
	public:
		// Creates a new instance of this detail layout class for a specific detail view requesting it.
		static TSharedRef<IDetailCustomization> MakeInstance(const TWeakPtr<ISequencer>& Sequencer);

		//~ Begin ILayoutDetails overrides.
		virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
		//~ End ILayoutDetails overrides.

	private:
		void OnSaveRetargetersClicked(UAnimGenOfflineGeneratorSection& GeneratorSection) const;
		bool FilterAnimSequences(const FAssetData& AssetData, const USkeleton* Skeleton) const;
		static void OnCreateNewButtonClicked(UAnimGenOfflineGeneratorSection& GeneratorSection);

	private:
		TWeakPtr<ISequencer> Sequencer;
		static FString LastExportPath;
	};
} // namespace UE::AnimGenOffline
