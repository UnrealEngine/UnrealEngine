// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateStyle.h"

class FEntityEditorStyle final : public FSlateStyleSet
{
private:
	// This pattern is preferred to use MakeUnique with a non-public constructor
	struct FPrivateToken { explicit FPrivateToken() = default; };

public:
	explicit FEntityEditorStyle(FPrivateToken);
	
	virtual ~FEntityEditorStyle() override;

	static ENTITYEDITOR_API FEntityEditorStyle& Get();
	
private:
	static TUniquePtr<FEntityEditorStyle> Instance;
};
