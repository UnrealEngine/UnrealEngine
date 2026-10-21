// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Misc/AssertionMacros.h"
#include "RigVMPythonUtils.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"

/**
 * Returns the Python name of the UFunction FunctionName on Class, such as add_link.
 * Fails to compile when ClassName has no member named FunctionName. An overloaded FunctionName compiles, which GET_FUNCTION_NAME_CHECKED refuses.
 * Returns an empty name, and ensures, when Class neither derives from nor implements ClassName.
 */
#define UE_GET_RIGVM_PYTHON_FUNCTION_NAME_CHECKED_FROM_CLASS(Class, ClassName, FunctionName) \
	RigVMPythonUtils::Private::FunctionToPythonName<ClassName>( \
		Class, \
		[]() \
		{ \
			struct FFunctionNameCheck : ClassName \
			{ \
				FFunctionNameCheck() = delete; \
				using ClassName::FunctionName; \
			}; \
			return FName(#FunctionName); \
		}())

/** Returns the Python name of the UFunction FunctionName on ClassName, such as add_link. Fails to compile when ClassName has no member named FunctionName. */
#define UE_GET_RIGVM_PYTHON_FUNCTION_NAME_CHECKED(ClassName, FunctionName) \
	UE_GET_RIGVM_PYTHON_FUNCTION_NAME_CHECKED_FROM_CLASS(ClassName::StaticClass(), ClassName, FunctionName)

namespace RigVMPythonUtils
{
	/** Names of the Python variables that GeneratePythonContextCommands defines and the generated commands use. */
	namespace ScriptVariableNames
	{
		inline constexpr TCHAR Asset[] = TEXT("asset");
		inline constexpr TCHAR RuntimeAsset[] = TEXT("runtime_asset");
		inline constexpr TCHAR Factory[] = TEXT("factory");
		inline constexpr TCHAR Library[] = TEXT("library");
		inline constexpr TCHAR LibraryController[] = TEXT("library_controller");
	}

	/** Returns the Python expression that names InStruct, such as unreal.RigElementKey. Returns an empty name without Python. */
	RIGVMDEVELOPER_API FString StructToPythonName(const UScriptStruct* InStruct);

	/** Returns the Python expression that names InClass, such as unreal.RigVMController. Returns an empty name without Python. */
	RIGVMDEVELOPER_API FString ClassToPythonName(const UClass* InClass);

	/** Returns the Python name of the UFunction InFunctionName on InClass, such as add_link. Returns an empty name when InClass has no such UFunction, or without Python. */
	RIGVMDEVELOPER_API FString FunctionToPythonName(const UClass* InClass, const FName& InFunctionName);

	/** Returns the Python name of the property InPropertyName on InStruct, such as tool_tip. Returns an empty name when InStruct has no such property, or without Python. */
	RIGVMDEVELOPER_API FString PropertyToPythonName(const UStruct* InStruct, const FName& InPropertyName);

	namespace Private
	{
		/** Returns the Python name of the UFunction InFunctionName on InClass. Returns an empty name, and ensures, when InClass neither derives from nor implements ClassType. */
		template<typename ClassType>
		FString FunctionToPythonName(const UClass* InClass, const FName& InFunctionName)
		{
			bool bDerivesFromOrImplements = false;
			if constexpr (TIsIInterface<ClassType>::Value)
			{
				bDerivesFromOrImplements = InClass->ImplementsInterface(ClassType::UClassType::StaticClass());
			}
			else
			{
				bDerivesFromOrImplements = InClass->IsChildOf(ClassType::StaticClass());
			}

			if (!ensureMsgf(bDerivesFromOrImplements, TEXT("%s neither derives from nor implements %s"), *InClass->GetName(), *GetTypeName<ClassType>()))
			{
				return FString();
			}

			return RigVMPythonUtils::FunctionToPythonName(InClass, InFunctionName);
		}
	}
}
