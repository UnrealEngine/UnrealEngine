// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//       Enum Name         Asset Ptr                                | Margin (LTRB) | ISO | Distance from baseline (0 - 1.0) | Font


//Basic Tiles
DECL_TILE_LAYERED(DefaultTile, CodeBlock_Background,                            FMargin(4.0f), 4.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(DefaultTile_NoPadding, CodeBlock_Background,					FMargin(0.0f), 0.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(DefaultTile_Solid_L, CodeBlock_Background,					FMargin(0.0f), 0.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(RoundedTile, CodeBlock_Background_Rounded,                    FMargin(4.0f), 4.0f, 1.0f, FONT_BODY)
DECL_TILE(BorderTile, CodeBlock_Border,										    FMargin(4.0f), 4.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(PlaceholderTile, CodeBlock_Background,                        FMargin(4.0f), 4.0f, 1.0f, FONT_BODY)
DECL_TILE(GlowTile, CodeBlock_BorderGlow,										FMargin(4.0f), 4.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(ReturnTile, CodeBlock_Background,								FMargin(4.0f), 4.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(ArrayTile, CodeBlock_Background_Array,                        FMargin(4.0f), 4.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(ScopedConditional, CodeBlock_Background_ScopedConditional,    FMargin(4.0f), 4.0f, 1.0f, FONT_BODY)
DECL_TILE(ProgramTile, CodeBlock_Background_Program,					        FMargin(4.0f), 4.0f, 1.0f, FONT_BODY)
DECL_TILE(InterlineTile, SolidWhite,									        FMargin(4.0f), 4.0f, 1.0f, FONT_BODY)
DECL_TILE(ScopeCloseTile, SolidWhite,									        FMargin(4.0f), 4.0f, 1.0f, FONT_BODY)
DECL_TILE(DividerTile, CodeTile_RoundedDivider,							        FMargin(4.0f), 4.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(AttributeTile, CodeBlock_Background_ScopedConditional,		FMargin(4.0f), 4.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(PrePost_RoundedBox, PrePost_RoundedBox,						FMargin(4.0f), 4.0f, 1.0f, FONT_BODY)
DECL_TILE(HiddenTile, Blank,													FMargin(4.0f), 4.0f, 0.5f, FONT_BODY)

//Dot Syntax
DECL_TILE_LAYERED(DefaultTile_Dotted_LR,    CodeBlock_Background,           FMargin(0.0f), 0.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(DefaultTile_Dotted_R,     CodeBlock_Background,           FMargin(0.0f), 0.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(DefaultTile_Dotted_L,		CodeBlock_Background,			FMargin(0.0f), 0.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(DefaultTile_Dotted_LR_E,  CodeBlock_Background,           FMargin(0.0f), 0.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(DefaultTile_Dotted_R_E,   CodeBlock_Background,           FMargin(4.0f), 4.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(DefaultTile_Sunken,		CodeBlock_Background,			FMargin(0.0f), 0.0f, 1.0f, FONT_BODY)

DECL_TILE_LAYERED(RoundedTile_Dotted_LR,    CodeBlock_Background_Rounded,   FMargin(0.0f), 0.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(RoundedTile_Dotted_R,     CodeBlock_Background_Rounded,   FMargin(0.0f), 0.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(RoundedTile_Dotted_L,		CodeBlock_Background_Rounded,	FMargin(0.0f), 0.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(RoundedTile_Dotted_LR_E,  CodeBlock_Background_Rounded,   FMargin(0.0f), 0.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(RoundedTile_Dotted_R_E,   CodeBlock_Background_Rounded,   FMargin(4.0f), 4.0f, 1.0f, FONT_BODY)
DECL_TILE_LAYERED(RoundedTile_Sunken,		CodeBlock_Background_Rounded,	FMargin(.5f), 0.0f, 1.0f, FONT_BODY)

//Text Tiles
DECL_TILE(DefaultText,                  SolidWhite, FMargin(4.0f), 0.0f, 1.0f, FONT_BODY)
DECL_TILE_TEXTCOLOR(DefaultText_White,  SolidWhite, FMargin(4.0f), 0.0f, 1.0f, FONT_BODY, FLinearColor(1.0f, 1.0f, 1.0f))
DECL_TILE(DefaultText_ExtraPadding,     SolidWhite, FMargin(8.0f), 0.0f, 1.0f, FONT_BODY)
DECL_TILE(EmptyTextTile,                SolidWhite, FMargin(1.0f), 0.0f, 1.0f, FONT_BODY)
DECL_TILE(ScopedConditionalTextTile,    SolidWhite, FMargin(10.0f, 0.0f, 0.0f, 0.0f), 0.0f, 1.0f, FONT_BODY)
DECL_TILE(ReturnTextTile,               SolidWhite, FMargin(12.0f, 0.0f, 0.0f, 0.0f), 0.0f, 1.0f, FONT_BODY)
DECL_TILE(CallTextTile,                 SolidWhite, FMargin(10.0f, 0.0f, 10.0f, 0.0f), 0.0f, 1.0f, FONT_BODY)
DECL_TILE(NoRightPaddingText,			SolidWhite, FMargin(4.0f, 0.0f, 0.0f, 0.0f), 0.0f, 1.0f, FONT_BODY)
DECL_TILE(NoLeftPaddingText,			SolidWhite, FMargin(0.0f, 4.0f, 0.0f, 0.0f), 0.0f, 1.0f, FONT_BODY)

// Image Tiles
DECL_TILE(Dot, MemberAccessDot,				FMargin(-8.0f,  -8.0f, -8.0f,  -8.0f),   -7.0f, 0.0f, FONT_BODY)
DECL_TILE(TypeArrow, TypeIdentifierSymbol,		FMargin(-4.0f,  0.0f,  -4.0f,   0.0f),   .0f,  0.5f, FONT_BODY)
DECL_TILE(PostPointer, PointerSymbol,			FMargin(-16.0f, 0.0f,   0.0f,   0.0f),   .0f,   1.7f, FONT_BODY)
DECL_TILE(PostOption, OptionalSymbol,			FMargin(-16.0f, 0.0f,   0.0f,   0.0f),   .0f,   1.7f, FONT_BODY)
DECL_TILE(PrePointer, PointerSymbol,			FMargin(0.0f,   0.0f,  -16.0f,  0.0f),   .0f,   1.7f, FONT_BODY)
DECL_TILE(PreOption, OptionalSymbol,			FMargin(0.0f,   0.0f,  -16.0f,  0.0f),   .0f,   1.7f, FONT_BODY)

// Image Tile Icons
DECL_TILE(class_icon, class_icon,						FMargin(4.0f),  0.0f, 0.5f, FONT_BODY)
DECL_TILE(enum_icon,  enum_icon,						FMargin(4.0f),  0.0f, 0.5f, FONT_BODY)
DECL_TILE(enum_member_icon,  enum_icon_list,			FMargin(4.0f),  0.0f, 0.5f, FONT_BODY)
DECL_TILE(function_icon,  fn_icon,						FMargin(4.0f),  0.0f, 0.5f, FONT_BODY)
DECL_TILE(value_icon,  val,							FMargin(0.0f),  0.0f, 0.5f, FONT_BODY)
DECL_TILE(module_icon,  module_icon,					FMargin(4.0f),  0.0f, 0.5f, FONT_BODY)
DECL_TILE(package_icon,  pkg_icon,						FMargin(4.0f),  0.0f, 0.5f, FONT_BODY)
DECL_TILE(variable_icon,  var,							FMargin(4.0f),  0.0f, 0.5f, FONT_BODY)
DECL_TILE(blank_icon,  Blank,							FMargin(4.0f),  0.0f, 0.5f, FONT_BODY)
DECL_TILE(InsertElementSymbol, InsertElementSymbol,	FMargin(4.0f),  0.0f, 0.5f, FONT_BODY)
//       Enum Name         Asset Ptr                                | Margin (LTRB) | ISO | Distance from baseline (0 - 1.0) | Font
