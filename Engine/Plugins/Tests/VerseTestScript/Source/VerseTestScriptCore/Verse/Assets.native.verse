# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using {/Verse.org/Native }

MakeAsset<native><public>(asset_type:subtype(asset), AssetPath:string)<converges>:asset_type
MakeTextureAsset<native><public>(AssetPath:string, Width:float, Height:float)<converges>:texture
MakeFontFamilyAsset<native><public>(FamilyType:subtype(font_family), AssetPath:string, Faces:[]font_face_desc)<converges>:font_family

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

font_family<native><public> := class<computes><final><public>(asset) {}
font_face_desc<native><public> := struct<computes>:
    Weight<native><public>:float = 400.0
