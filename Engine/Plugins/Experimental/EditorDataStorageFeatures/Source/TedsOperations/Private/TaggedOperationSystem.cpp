// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TaggedOperationSystem.h"

#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "TedsOperationColumns.h"
#include "TedsOperationInput.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TaggedOperationSystem)

void UTaggedOperationSystem::RegisterTables(UE::Editor::DataStorage::ICoreProvider& Storage)
{
	using namespace UE::Editor::DataStorage::Operations;

	const UScriptStruct* Tag = GetOperationTag();
	if (!ensureMsgf(Tag && Tag->IsChildOf(FEditorDataStorageTag::StaticStruct()),
		TEXT("%s needs an operation tag derived from FEditorDataStorageTag."), *GetClass()->GetName()))
	{
		return;
	}

	const FString Prefix = GetClass()->GetName();
	OperationTable = Storage.RegisterTable({ FApplyColumn::StaticStruct(), Tag }, FName(Prefix + TEXT("_Operations")));
	InputTable = Storage.RegisterTable({ FSourceColumn::StaticStruct(), Tag }, FName(Prefix + TEXT("_Inputs")));
	InputTableDescr = Storage.RegisterTable({ FSourceColumn::StaticStruct(), Tag, FDescriptionColumn::StaticStruct() },
		FName(Prefix + TEXT("_InputsDescr")));
}

const UScriptStruct* UTaggedOperationSystem::GetOperationTag() const
{
	return nullptr;
}

void UTaggedOperationSystem::GetQueryDescription(UE::Editor::DataStorage::FQueryDescription& OutDescription) const
{
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::Editor::DataStorage::Operations;

	if (const UScriptStruct* Tag = GetOperationTag())
	{
		OutDescription = Select().Where().All<FApplyColumn>().All(Tag).Compile();
	}
	else
	{
		Super::GetQueryDescription(OutDescription);
	}
}
