// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFAnimNodeDescEx)

namespace UE::UAF
{
#if WITH_EDITORONLY_DATA
	namespace Private
	{
		static bool GShowBakedAnimNodeDesc = false;
		FAutoConsoleVariableRef CVar_ShowBakedAnimNodeData(TEXT("UAF.ShowBakedAnimNodeDesc"), GShowBakedAnimNodeDesc, TEXT("Whether or not to show the baked anim node data within FUAFAnimNodeDescEx"));
	}
#endif

	void FUAFAnimNodeDescEx::Build(const TInstancedStruct<FUAFAnimNodeDesc>& Base, const TArray<TInstancedStruct<FUAFModifierAnimNodeDesc>>& Modifiers)
	{
		BakedNode = Base;

		for (const TInstancedStruct<FUAFModifierAnimNodeDesc>& Modifier : Modifiers)
		{
			if (!Modifier.IsValid())
			{
				// Ignore empty modifiers
				continue;
			}

			// Copy our modifier, it will form our new base
			TInstancedStruct<FUAFModifierAnimNodeDesc> NewBase = Modifier;

#if WITH_EDITORONLY_DATA
			// Show modifier children in the 'BakedData' member for debugging purposes
			NewBase->bShowChildren = true;
#endif

			// Assign our current sub-tree to our new base
			const FProperty* ChildProperty = Modifier.GetScriptStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FUAFModifierAnimNodeDesc, Input));
			check(ChildProperty != nullptr);

			FInstancedStruct* NestedStruct = ChildProperty->ContainerPtrToValuePtr<FInstancedStruct>(NewBase.GetMutableMemory(), 0);
			*NestedStruct = (const FInstancedStruct&)BakedNode;

			// Update our new base
			BakedNode = MoveTemp(NewBase);
		}

#if WITH_EDITORONLY_DATA
		BaseNode = Base;
		ModifierNodes = Modifiers;
		bShowBakedNode = Private::GShowBakedAnimNodeDesc;

		for (TInstancedStruct<FUAFModifierAnimNodeDesc>& Modifier : ModifierNodes)
		{
			if (!Modifier.IsValid())
			{
				// Ignore empty modifiers
				continue;
			}

			// Hide modifier children in the modifier list
			Modifier->bShowChildren = false;
		}
#endif
	}

#if WITH_EDITORONLY_DATA
	void FUAFAnimNodeDescEx::Refresh()
	{
		Build(BaseNode, ModifierNodes);
	}

	void FUAFAnimNodeDescEx::PostSerialize(const FArchive& Ar)
	{
		if (Ar.IsLoading())
		{
			Refresh();
		}
	}

	bool FUAFAnimNodeDescEx::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
	{
		// We provide a custom import text in order to be able to refresh our cached data.
		// We disable custom native overrides and call into the default impl.
		const bool bAllowNativeOverride = false;
		const TCHAR* Result = StaticStruct()->ImportText(Buffer, this, Parent, PortFlags, ErrorText, StaticStruct()->GetName(), bAllowNativeOverride);

		Refresh();

		return Result != nullptr;
	}
#endif
}
