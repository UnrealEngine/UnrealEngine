// Copyright Epic Games, Inc. All Rights Reserved.
#include "Layouts/SoundControlBusMixLayout.h"

#include "DetailLayoutBuilder.h"
#include "SoundControlBusMix.h"

namespace AudioModulationEditor
{
	namespace SoundControlBusMixLayoutPrivate
	{
		// Per mix, the number of live customizations, one per details panel showing it.
		TMap<TWeakObjectPtr<USoundControlBusMix>, int32> DisplayCounts;

	} // namespace SoundControlBusMixLayoutPrivate
} // namespace AudioModulationEditor

FSoundControlBusMixLayoutCustomization::~FSoundControlBusMixLayoutCustomization()
{
	using namespace AudioModulationEditor::SoundControlBusMixLayoutPrivate;

	for (const TWeakObjectPtr<USoundControlBusMix>& WeakMix : CustomizedMixes)
	{
		int32* const DisplayCount = DisplayCounts.Find(WeakMix);
		if (!ensure(DisplayCount))
		{
			continue;
		}

		--(*DisplayCount);
		if (*DisplayCount == 0)
		{
			DisplayCounts.Remove(WeakMix);

			// UObjects can already be torn down when a cached details view is released at module shutdown.
			if (!UObjectInitialized())
			{
				continue;
			}

			if (USoundControlBusMix* const Mix = WeakMix.Get())
			{
				Mix->DeactivateIfActivatedInEditor();
			}
		}
	}
}

void FSoundControlBusMixLayoutCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	using namespace AudioModulationEditor::SoundControlBusMixLayoutPrivate;

	CustomizedMixes = DetailBuilder.GetObjectsOfTypeBeingCustomized<USoundControlBusMix>();
	for (const TWeakObjectPtr<USoundControlBusMix>& WeakMix : CustomizedMixes)
	{
		++DisplayCounts.FindOrAdd(WeakMix);
	}
}
