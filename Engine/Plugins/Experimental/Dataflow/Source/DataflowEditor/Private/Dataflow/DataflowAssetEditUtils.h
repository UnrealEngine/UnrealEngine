// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/NameTypes.h"

///////////////////////////////////////////////////////////

class UDataflow;
struct FEdGraphPinType;

struct FInstancedPropertyBag;
struct FPropertyBagPropertyDesc;

/**
* Set to functions to modify a dataflow asset programmatically 
* all changes are wrapped inside a scoped transaction as well and propertly marked the asset as modified if needed
*/
namespace UE::Dataflow
{
	static const FName DefaultNewVariableBaseName = "NewVariable";

	struct FEditAssetUtils
	{
		/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
		//
		// Variables API
		//
		/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

		/**
		* Add a new Dataflow asset variable
		* If BaseName already exists, use it to generate a unique name by adding an increment to it in the form of BaseName_##
		*/
		static FName AddNewVariable(UDataflow* DataflowAsset, FName BaseName = DefaultNewVariableBaseName);

		/**
		* Remove a Dataflow asset variable
		*/
		static void DeleteVariable(UDataflow* DataflowAsset, FName VariableName);

		/**
		* Rename a Dataflow asset variable
		*/
		static void RenameVariable(UDataflow* DataflowAsset, FName OldVariableName, FName NewVariableName);

		/**
		* Duplicate a Dataflow asset variable
		* the new variable name will be generate uniquely based on the name of the original variable
		*/
		static FName DuplicateVariable(UDataflow* DataflowAsset, FName VariableName);

		/**
		* Set the type of a Dataflow asset variable
		*/
		static void SetVariableType(UDataflow* DataflowAsset, FName VariableName, const FEdGraphPinType& PinType);

		/*
		* Set value of a Dataflow asset variable from an property in a propertybag
		* Name and type must match for the operation to be successful
		*/
		static void SetVariableValue(UDataflow* DataflowAsset, FName VariableName, const FInstancedPropertyBag& SourceBag);

		/**
		* Copy a variable to clipboard
		*/
		static void CopyVariableToClipboard(UDataflow* DataflowAsset, FName VariableName);

		/**
		* Paste a variable from clipboard and return its name
		*/
		static FName PasteVariableFromClipboard(UDataflow* DataflowAsset);
	};
}
