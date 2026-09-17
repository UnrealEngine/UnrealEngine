// Copyright Epic Games, Inc. All Rights Reserved.

#include "GraphDsl/DslValueForms.h"

namespace UE::GraphDsl::Values
{
	bool StripRefPrefix(const FString& Text, FString& OutPath)
	{
		for (const TCHAR* Prefix : { ObjPrefix, ClassPrefix, SoftPrefix })
		{
			if (Text.StartsWith(Prefix, ESearchCase::CaseSensitive))
			{
				OutPath = Text.Mid(FCString::Strlen(Prefix));
				return true;
			}
		}
		return false;
	}

	bool IsTupleForm(const FDslForm& Form)
	{
		if (Form.Kind != EDslFormKind::List || Form.Items.Num() < 2)
		{
			return false;
		}
		for (const FDslForm& Item : Form.Items)
		{
			if (Item.Kind != EDslFormKind::Int && Item.Kind != EDslFormKind::Float)
			{
				return false;
			}
		}
		return true;
	}

	bool IsStructForm(const FDslForm& Form)
	{
		return Form.Kind == EDslFormKind::List && !Form.Items.IsEmpty()
			&& Form.Items[0].Kind == EDslFormKind::Symbol
			&& Form.Items[0].StringValue.Equals(TEXT("struct"), ESearchCase::CaseSensitive);
	}

	bool ParseStructPairs(const FDslForm& Form, TArray<TPair<FString, const FDslForm*>>& OutPairs)
	{
		OutPairs.Reset();
		if (!IsStructForm(Form))
		{
			return false;
		}
		int32 Index = 1;
		if (Index < Form.Items.Num() && !Form.Items[Index].IsKeyword())
		{
			++Index; // informational type tag
		}
		for (; Index < Form.Items.Num(); Index += 2)
		{
			const FDslForm& Key = Form.Items[Index];
			if (!Key.IsKeyword() || Index + 1 >= Form.Items.Num())
			{
				return false;
			}
			OutPairs.Emplace(Key.KeywordBody(), &Form.Items[Index + 1]);
		}
		return true;
	}
}
