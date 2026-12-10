# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using {/Verse.org/Native }

MakeAsset<native><public>(asset_type:subtype(asset), AssetPath:string)<converges>:asset_type

@import_as("/Script/VerseCompileBench.UVerseAssetPtr")
asset_base<native> := class<computes><public>{}

asset<native><public> := class<computes><public>(asset_base):
    SetPath<native><public>(InPath:string)<transacts>:void
