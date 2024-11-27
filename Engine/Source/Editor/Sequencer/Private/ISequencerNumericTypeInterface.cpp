// Copyright Epic Games, Inc. All Rights Reserved.

#include "ISequencerNumericTypeInterface.h"
#include "PropertyHandle.h"

namespace UE::Sequencer
{

int32 FSequencerNumericTypeInterface::GetRelevancyScore(const ISequencer& Sequencer, TSharedPtr<IPropertyHandle> Property) const
{
	if (Property)
	{
		const FString& MetaUIDisplayAsString = Property->GetMetaData(TEXT("UIFrameDisplayAs"));

		const bool bIsDurationProperty = MetaUIDisplayAsString.Equals(TEXT("Duration"), ESearchCase::IgnoreCase);

		// Don't use non-duration intents for duration properties and visa-versa
		if ((Intent == ENumericIntent::Duration) == bIsDurationProperty)
		{
			return 0;
		}
	}

	return Intent == ENumericIntent::Position ? 0 : MIN_int32;
}

} // namespace UE::Sequencer