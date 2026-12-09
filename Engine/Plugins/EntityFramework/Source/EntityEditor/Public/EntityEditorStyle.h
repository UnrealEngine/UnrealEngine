// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
