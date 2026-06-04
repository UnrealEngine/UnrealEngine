// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolsetRegistryManifest.h"

#include "UObject/Class.h"
#include "UObject/UnrealType.h"

#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/Toolset.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ToolsetRegistryManifest)

namespace UE::ToolsetRegistry
{
	bool IsBakedParamNullable(const UFunction* OwningFunction, FName ParamName)
	{
		check(OwningFunction);
		const UClass* OwningClass = OwningFunction->GetOwnerClass();
		check(OwningClass);

		const FString ToolsetName = FFunctionLibraryToolset::GetToolsetClassName(OwningClass);
		check(!ToolsetName.IsEmpty());

		const auto SubsystemOrError = UToolsetRegistrySubsystem::Get();
		check(SubsystemOrError.HasValue());

		const TSharedPtr<FToolset> Toolset =
			SubsystemOrError.GetValue()->ToolsetRegistry.Find(ToolsetName);
		check(Toolset);

		// Subclasses of FToolset that dispatch UFunctions must override GetManifestEntry; the
		// reference converter's null check assumes a manifest-driven dispatch path.
		const FToolsetManifestEntry* Entry = Toolset->GetManifestEntry();
		check(Entry);

		const FToolsetToolManifestEntry* Tool = Entry->Tools.Find(OwningFunction->GetFName());
		check(Tool);

		return Tool->NullableParams.Contains(ParamName);
	}
}
