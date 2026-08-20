// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Diagnostics/Diagnostics.h"

class UStruct;

namespace Verse
{
struct FDiagnosticLocus;
}
using FSolDiagnosticLocus = Verse::FDiagnosticLocus;

namespace uLang
{
class CDataDefinition;
class CFunction;
class CAstNode;
class CExpressionBase;
}

enum class ESolarisImportType
{
	Verse,
	UHT,
	Script,
};

template<typename UEObjectType>
struct FSolarisScopeBindingDataBase
{
	// The AST node that can be used in errors to link to where this scope was defined.
	const uLang::CAstNode* DefinitionAstNode = nullptr;

	/// The UObject corresponds to this uLang type
	UEObjectType* UEObject = nullptr;

	// If set, the index in the object creator if the import_as must be delayed (i.e. blueprint UClasses)
	int DelayedImportAsIndex = INDEX_NONE;

	// Describes the type of import specified.
	ESolarisImportType ImportType = ESolarisImportType::Verse;

	// If set, this UEObject is native bound
	bool bIsNativeBound = false;

	// Name specified in the import_as attribute.
	FString ImportName;
};

/** Binding information to lookup with uLang classes */
struct FSolarisScopeBindingDataSimple : FSolarisScopeBindingDataBase<UStruct>
{
};

/** Binding for coroutine task classes */
struct FVerseTaskClassBinding : FSolarisScopeBindingDataSimple
{
	UFunction* TaskUpdateFunction = nullptr;
	FProperty* ParmProperty = nullptr;
};

/** Binding data for full classes */
struct FSolarisScopeBindingData : FSolarisScopeBindingDataSimple
{
	FSolarisScopeBindingData* SuperClassBindingData = nullptr;

	UFunction* InitCDOOrStructFactoryFunction = nullptr;
	UFunction* BlockFunction = nullptr;
	UFunction* InitInstanceFunction = nullptr;
	UFunction* StructOverrideFactoryFunction = nullptr;

	struct FDataMemberInitializer
	{
		const uLang::CDataDefinition* DataMember;
		const uLang::CExpressionBase* ValueExpr;
		FProperty* Property;

		FDataMemberInitializer(const uLang::CDataDefinition* DataMember, const uLang::CExpressionBase* ValueExpr, FProperty* Property)
			: DataMember(DataMember)
			, ValueExpr(ValueExpr)
			, Property(Property)
		{
		}
	};
	
	TArray<FDataMemberInitializer> DataMemberInitializers;
};

/// Binding information stored along with uLang methods
struct FSolarisFunctionBindingData
{
	/// Flags if the function is intended to have a native binding -- so we don't have to continuously query the semantic program
	bool bIsNative = false;

	FProperty* ParmProperty = nullptr;

	FProperty* InstancingGraphParmProperty = nullptr;

	FProperty* CurrentlyInstantiatedObjectParmProperty = nullptr;

	/// If this function is a coroutine, this is the binding for its task class.
	TOptional<FVerseTaskClassBinding> TaskClass;

	UFunction* GetUEFunctionChecked() const
	{
		ULANG_ASSERT(UEFunction);
		return UEFunction;
	}

	UFunction* GetUEFunctionNullable() const
	{
		return UEFunction;
	}

	void SetUEFunction(UFunction* InUEFunction)
	{
		UEFunction = InUEFunction;
	}

private:

	/// The UFunction that corresponds to this function.
	UFunction* UEFunction = nullptr;
};

struct FSolarisEnumerationBindingData : FSolarisScopeBindingDataBase<UEnum>
{
};
