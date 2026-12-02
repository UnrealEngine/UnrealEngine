# Copyright Epic Games, Inc. All Rights Reserved.

using {/Verse.org/Native }

MakeAsset<native><public>(asset_type:subtype(asset), AssetPath:string)<converges>:asset_type
MakeTextureAsset<native><public>(AssetPath:string, Width:float, Height:float)<converges>:texture

@import_as("/Script/VerseTestScriptCore.UVerseTestScriptAssetPtr")
asset_base<native> := class<computes><public>{}

asset<native><public> := class<computes><public>(asset_base):
    SetPath<native><public>(InPath:string)<transacts>:void

material_like<native><public> := interface<public><computes>{}
image_dimensions<native><public> := interface<computes>:
    Height<public>:float
    Width<public>:float

texture_base<native><public> := class<computes><public>(asset) {}
texture<native><public> := class<computes><final><public>(texture_base, material_like, image_dimensions):
    Height<native><override>:float = 0.0
    Width<native><override>:float = 0.0
