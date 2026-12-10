// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/BehaviorTreeGraphSearch.h"

#include "BehaviorTree/BehaviorTreeTypes.h"
#include "EdGraph/EdGraphNode.h"
#include "GameplayTagContainer.h"
#include "Scripting/BehaviorTreeScriptingTypes.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/UnrealType.h"

namespace UE::BehaviorTreeScripting::Private
{
	bool FieldPropertyMatchesSearchTokens(const TArray<FString>& Tokens, EBehaviorTreeSearchType SearchType, const FProperty* Property
		, const void* PropertySource)
	{
		if (Property == nullptr || PropertySource == nullptr)
		{
			return false;
		}

		const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Property);
		if (ArrayProp && ArrayProp->Inner)
		{
			FScriptArrayHelper ArrayHelper(ArrayProp, ArrayProp->ContainerPtrToValuePtr<void>(PropertySource));
			for (int32 Index = 0; Index < ArrayHelper.Num(); ++Index)
			{
				if (FieldPropertyMatchesSearchTokens(Tokens, SearchType, ArrayProp->Inner, ArrayHelper.GetRawPtr(Index)))
				{
					return true;
				}
			}
		}

		const FStructProperty* StructProp = CastField<FStructProperty>(Property);
		if (StructProp && StructProp->Struct)
		{
			if (StructProp->Struct->IsChildOf(FBlackboardKeySelector::StaticStruct()))
			{
				return SearchType == EBehaviorTreeSearchType::BlackboardKey && StringMatchesSearchTokens(Tokens
					, Property->ContainerPtrToValuePtr<FBlackboardKeySelector>(PropertySource)->SelectedKeyName.ToString());
			}
			if (StructProp->Struct->IsChildOf(FGameplayTag::StaticStruct()))
			{
				return SearchType == EBehaviorTreeSearchType::GameplayTag && StringMatchesSearchTokens(Tokens
					, Property->ContainerPtrToValuePtr<FGameplayTag>(PropertySource)->ToString());
			}
			const void* StructAddress = StructProp->ContainerPtrToValuePtr<void>(PropertySource);
			for (TFieldIterator<FProperty> It(StructProp->Struct); It; ++It)
			{
				if (FieldPropertyMatchesSearchTokens(Tokens, SearchType, *It, StructAddress))
				{
					return true;
				}
			}
		}
		else if (const FNameProperty* NameProperty = CastField<FNameProperty>(Property))
		{
			return SearchType == EBehaviorTreeSearchType::BlackboardKey && StringMatchesSearchTokens(Tokens
				, NameProperty->ContainerPtrToValuePtr<FName>(PropertySource)->ToString());
		}

		return false;
	}

	bool StringMatchesSearchTokens(const TArray<FString>& Tokens, const FString& ComparisonString)
	{
		for (const FString& Token : Tokens)
		{
			if (!ComparisonString.Contains(Token))
			{
				return false;
			}
		}
		return true;
	}

	FString GetNodeSearchString(const UEdGraphNode& Node, const FString& NodeTitle)
	{
		const FString SearchString = NodeTitle + Node.GetClass()->GetName() + Node.NodeComment;
		return SearchString.Replace(TEXT(" "), TEXT(""));
	}

	FString GetSubnodeSearchString(const UEdGraphNode& Node, const FString& NodeTitle, const UObject* Instance)
	{
		return GetNodeSearchString(Node, NodeTitle) + GetNameSafe(Instance ? Instance->GetClass() : nullptr);
	}

	bool InstancePropertyMatchesSearchTokens(const TArray<FString>& Tokens, EBehaviorTreeSearchType SearchType, const UObject* Instance)
	{
		if (Instance == nullptr || SearchType == EBehaviorTreeSearchType::Node)
		{
			return false;
		}
		for (const FProperty* Property = Instance->GetClass()->PropertyLink; Property != nullptr; Property = Property->PropertyLinkNext)
		{
			if (FieldPropertyMatchesSearchTokens(Tokens, SearchType, Property, Instance))
			{
				return true;
			}
		}
		return false;
	}
}
