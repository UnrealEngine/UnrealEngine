// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Internationalization/Text.h"

#define UE_API ENGINE_API

/**
*Const values for Find-in-Blueprints to tag searchable data
*/
struct FFindInBlueprintSearchTags
{
	/** Properties tag, for Blueprint variables */
	static UE_API const FText FiB_Properties;

	/** Components tags */
	static UE_API const FText FiB_Components;
	static UE_API const FText FiB_IsSCSComponent;
	/** End Components tags */

	/** Nodes tag */
	static UE_API const FText FiB_Nodes;

	/** Schema Name tag, to identify the schema that a graph uses */
	static UE_API const FText FiB_SchemaName;
	/** Uber graphs tag */
	static UE_API const FText FiB_UberGraphs;
	/** Function graph tag */
	static UE_API const FText FiB_Functions;
	/** Macro graph tag */
	static UE_API const FText FiB_Macros;
	/** Sub graph tag, for any sub-graphs in a Blueprint */
	static UE_API const FText FiB_SubGraphs;
	/** Extension graph tag, for any graphs in a Blueprint Extension */
	static UE_API const FText FiB_ExtensionGraphs;
	/** Blueprint extension tag. */
	static UE_API const FText FiB_Extensions;

	/** Name tag */
	static UE_API const FText FiB_Name;
	/** Native Name tag */
	static UE_API const FText FiB_NativeName;
	/** Class Name tag */
	static UE_API const FText FiB_ClassName;
	/** NodeGuid tag */
	static UE_API const FText FiB_NodeGuid;
	/** Default value */
	static UE_API const FText FiB_DefaultValue;
	/** Tooltip tag */
	static UE_API const FText FiB_Tooltip;
	/** Description tag */
	static UE_API const FText FiB_Description;
	/** Comment tag */
	static UE_API const FText FiB_Comment;
	/** Path tag */
	static UE_API const FText FiB_Path;
	/** Parent Class tag */
	static UE_API const FText FiB_ParentClass;
	/** Interfaces tag */
	static UE_API const FText FiB_Interfaces;
	/** Class that originally defined the function tag */
	static UE_API const FText FiB_FuncOriginClass;

	/** Pin type tags */

	/** Pins tag */
	static UE_API const FText FiB_Pins;

	/** Pin Category tag */
	static UE_API const FText FiB_PinCategory;
	/** Pin Sub-Category tag */
	static UE_API const FText FiB_PinSubCategory;
	/** Pin object class tag */
	static UE_API const FText FiB_ObjectClass;
	/** Pin IsArray tag */
	static UE_API const FText FiB_IsArray;
	/** Pin IsReference tag */
	static UE_API const FText FiB_IsReference;
	/** Glyph icon tag */
	static UE_API const FText FiB_Glyph;
	/** Style set the glyph belongs to */
	static UE_API const FText FiB_GlyphStyleSet;
	/** Glyph icon color tag */
	static UE_API const FText FiB_GlyphColor;

	// Identifier for metadata storage, completely unsearchable tag
	static UE_API const FText FiBMetaDataTag;
	/** End const values for Find-in-Blueprint */
};

/** Used for external gather functions to add Key/Value pairs to be placed into Json */
struct FSearchTagDataPair
{
	FSearchTagDataPair(FText InKey, FText InValue)
		: Key(InKey)
		, Value(InValue)
	{}

	FText Key;
	FText Value;
};


#undef UE_API

#endif