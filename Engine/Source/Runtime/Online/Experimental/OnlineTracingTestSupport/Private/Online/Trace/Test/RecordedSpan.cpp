// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/Trace/Test/RecordedSpan.h"

#include "Algo/Find.h"

namespace UE::Online::Trace::Test
{

namespace
{
	template <typename RecordType>
	const RecordType* FindRecordByName(const TArray<RecordType>& Records, const FAnsiStringView Name)
	{
		return Algo::FindByPredicate(Records, [Name](const RecordType& Record)
		{
			return FStringView(Record.Name).Equals(Name, ESearchCase::CaseSensitive);
		});
	}
}

const FRecordedAttribute* FRecordedEvent::FindAttribute(const FAnsiStringView AttributeName) const
{
	return FindRecordByName(Attributes, AttributeName);
}

const FRecordedAttribute* FRecordedSpan::FindAttribute(const FAnsiStringView AttributeName) const
{
	return FindRecordByName(Attributes, AttributeName);
}

const FRecordedEvent* FRecordedSpan::FindEvent(const FAnsiStringView EventName) const
{
	return FindRecordByName(Events, EventName);
}

} // UE::Online::Trace::Test
