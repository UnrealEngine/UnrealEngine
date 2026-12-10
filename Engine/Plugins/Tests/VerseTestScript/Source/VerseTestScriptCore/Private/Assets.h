// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "Containers/StringFwd.h"
#include "VerseAsset.h"
#include "VerseTestScriptCmd.font_face_desc.gen.h"

#include "Assets.generated.h"

UCLASS(MinimalAPI)
class UVerseTestScriptAssetPtr : public UVerseAsset
{
    GENERATED_BODY()
public:
    void SetAssetPath(const FString& InAssetPath);
};

namespace verse {
struct font_face_desc
{
    FONT_FACE_DESC_BODY()
    double Weight = 400.0;
};
}
