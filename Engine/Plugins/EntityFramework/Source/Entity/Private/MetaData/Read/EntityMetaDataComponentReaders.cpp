// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaData/Read/EntityMetaDataComponentReaders.h"
#include "MetaData/Tests/EntityMetaDataTestHooks.h"

#if WITH_EDITORONLY_DATA

namespace UE::EntityMetaData
{

using Read::FComponentReader;

/** The registered readers, in registration order. */
static TArray<FComponentReader>& GetComponentReaders()
{
	static TArray<FComponentReader> Readers;
	return Readers;
}

void Read::RegisterComponentReader(FComponentReader InReader)
{
	TArray<FComponentReader>& Readers = GetComponentReaders();
	if (FComponentReader* Existing = Readers.FindByPredicate([&InReader](const FComponentReader& Reader) { return Reader.Name == InReader.Name; }))
	{
		*Existing = MoveTemp(InReader);
		return;
	}
	Readers.Add(MoveTemp(InReader));
}

void Read::ForEachComponentReader(TFunctionRef<void(const FComponentReader& Reader)> InVisitor)
{
	for (const FComponentReader& Reader : GetComponentReaders())
	{
		InVisitor(Reader);
	}
}

} // namespace UE::EntityMetaData

#if WITH_DEV_AUTOMATION_TESTS
bool UE::EntityMetaData::Tests::Hooks::UnregisterComponentReader(FName InName)
{
	return GetComponentReaders().RemoveAll([InName](const Read::FComponentReader& Reader) { return Reader.Name == InName; }) > 0;
}
#endif

#endif // WITH_EDITORONLY_DATA
