// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlainPropsConfig.h"

#if PP_WITH_ENGINE_HOOKS

#include "PlainPropsLinker.h"
#include "PlainPropsRestoreOverridableInternal.h"
#include "PlainPropsUObjectLoadSave.h"
#include "UObject/LinkerSave.h"
#include "UObject/OverridableManager.h"

namespace PlainProps::UE
{

////////////////////////////////////////////////////////////////////////////////
FType			IndexStruct(const UStruct*);
FType			IndexStructMeta(const UStruct*);
const UStruct*	SkipEmptyBases(const UStruct*);



////////////////////////////////////////////////////////////////////////////////
FUObjectPacket CreateUObjectPacket(const FLinkerSave& LinkerSave, TArray<FText>* OutTexts)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CreateUObjectPacket);

	FLinkerPropertyBatch Properties(LinkerSave);
	FLinkerPropertyBindings Customs(Properties, GUE.Customs);
	FBatchSaver BatchSaver(Customs.Overlay, LinkerSave.ExportMap.Num());

	for (const FObjectExport& Export : LinkerSave.ExportMap)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SaveExport);

		const UStruct* Struct;

		if ((Struct = Cast<UStruct>(Export.Object)))
		{
			// Save data defined UStructs as meta structs (_C_META) with no archetype
			check(!FOverridableManager::Get().GetOverriddenProperties(Export.Object));
			FBindId Id = GUE.Names.IndexBindId(PlainProps::UE::IndexStructMeta(Struct));
			if (GUE.Customs.FindStruct(Id))
			{
				BatchSaver.SaveMeta(Id, Struct);
				continue;
			}
		}

		Struct = SkipEmptyBases(Export.Object->GetClass());
		FBindId Id = GUE.Names.IndexBindId(PlainProps::UE::IndexStruct(Struct));
		if (const FOverriddenPropertySet* Overriddes = FOverridableManager::Get().GetOverriddenProperties(Export.Object))
		{
			BatchSaver.SaveObjectWithOverrides(Id, Export.Object, *Overriddes, Export.Object->GetArchetype());
		}
		else if (GUE.Schemas.FindStruct(Id))
		{
			BatchSaver.Save(Id, Export.Object, Export.Object->GetArchetype());
		}
		else
		{
			BatchSaver.Skip(Id, Export.Object);
		}
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(BatchWrite);
	FUObjectPacket Ret = BatchSaver.Write();

	if (OutTexts != nullptr)
	{
		*OutTexts = MoveTemp(Properties.GrabTexts());
	}

	return Ret;
}

} // namespace PlainProps::UE

#endif // PP_WITH_ENGINE_HOOKS
