// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Data/Registry/PCGDataTypeIdentifier.h"

#include "CoreMinimal.h"

struct FPCGContext;
class IPythonScriptPlugin;
class UPCGMetadata;
enum class EPCGMetadataTypes : uint8;

// @todo_pcg: Replace the base64 JSON transport with a native binding API from PythonScriptPlugin once its PyConversion headers are public.
// @todo_pcg: Run the generated script in a private namespace so no helper names need cleanup in the console scope.
// @todo_pcg: Check the declared value type of an output pin when the script assigns it a param data object.
// @todo_pcg: Bail out early if a console global already uses a name the generator reserves, so cleanup never removes a user binding.

/** Generates and runs the Python script for PCG nodes whose pins are Python variables, then reads the output pins back. */
class FPCGPythonCodeGenerator
{
public:
	enum class EExecutionStatus : uint8
	{
		Success,
		ExecutionFailed
	};

	/** An input pin to bind into the Python namespace. */
	struct FInputPin
	{
		FName Label;

		/** Python expression for attribute set pins. None when the pin has no value to give. Not used for data pins. */
		FString PythonLiteral = TEXT("None");

		/** GetPathName() of the data for data pins. Empty for attribute set pins. */
		FString ObjectPath;

		/** Returns true if this pin carries a UPCGData object rather than an attribute set value. */
		bool IsDataPin() const { return !ObjectPath.IsEmpty(); }
	};

	/** An output pin to read back out of the Python namespace. */
	struct FOutputPin
	{
		FName Label;

		/** The value the script leaves in the pin's name must fit this type. */
		FPCGDataTypeIdentifier Type;
	};

	struct FWarning
	{
		FString Message;
	};

	struct FExecutionResult
	{
		EExecutionStatus Status = EExecutionStatus::Success;

		/** Full Python traceback for the Output Log. */
		FString FullTraceback;

		/** Concise error summary taken from the last traceback line, for the node badge. */
		FString ErrorSummary;

		TArray<FWarning> Warnings;
	};

	explicit FPCGPythonCodeGenerator(IPythonScriptPlugin& InPythonPlugin);

	/**
	 * Runs the user's script with the given pins bound, then writes any assigned output pin values into the output data of Context.
	 * ScriptFilePath is bound as __file__ and may be empty for an inline script. bLogScript logs the generated script before it runs.
	 */
	FExecutionResult Execute(
		FPCGContext* Context,
		const FString& UserScript,
		const FString& ScriptFilePath,
		TConstArrayView<FInputPin> InputPins,
		TConstArrayView<FOutputPin> OutputPins,
		bool bLogScript);

	/** Converts a pin label to a valid Python identifier, prefixing reserved and generated names. */
	static FString ToPythonIdentifier(const FString& InLabel);

	/** Returns true if the metadata type can cross into and out of Python as a value. */
	static bool IsSupportedMetadataType(EPCGMetadataTypes Type);

	/** Formats a double as a Python literal that reproduces the full precision and names values that are not finite. */
	static FString MakeLiteral(double Value);
	static FString MakeLiteral(int64 Value);
	static FString MakeLiteral(bool Value);
	static FString MakeLiteral(const FString& Value);
	static FString MakeLiteral(const FVector2D& Value);
	static FString MakeLiteral(const FVector& Value);
	static FString MakeLiteral(const FVector4& Value);
	static FString MakeLiteral(const FRotator& Value);
	static FString MakeLiteral(const FQuat& Value);
	static FString MakeLiteral(const FTransform& Value);

private:
	FString BuildScript(
		TConstArrayView<FInputPin> InputPins,
		const FString& UserScript,
		const FString& ScriptFilePath,
		TConstArrayView<FOutputPin> OutputPins) const;

	/** Reads the base64 JSON payload left by the generated collector and appends decoded values to the output data of Context. */
	void ExtractOutputs(TConstArrayView<FOutputPin> OutputPins, FPCGContext* Context, FExecutionResult& OutResult);

	void CleanupGlobals();

	IPythonScriptPlugin& PythonPlugin;
};
