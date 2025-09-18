// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StructUtils/InstancedStruct.h"

#include "Operation.generated.h"


namespace UE::Mutable
{
	namespace Private
	{
		class CodeRunner;
	}


	/** Copy (or move) a value to remove it's const.
	 *
	 * Instead of copy, a value will be moved if it is uniquely referenced. A value may not be unique due to:
	 * - Being being used in more than one subsequent input.
	 * - User holding additional references to it. Use MoveTemp whenever possible. */
	template<class T>
	TSharedPtr<T> CopyOrMove(const TSharedPtr<const T>&& Source)
	{
		if (Source.IsUnique())
		{
			return ConstCastSharedPtr<T>(Source);
		}
		else
		{
			return MakeShared<T>(*Source);
		}
	}
	

	/** Context of the External Operation. */
	class FContext
	{
		friend Private::CodeRunner;
		
	public:
		/** Returns and removes the input from the Context.
		 *
		 * Once called the owner is the requester. This allows CopyOrMove to move (see CopyOrMove for details). */
		MUTABLERUNTIME_API TSharedPtr<const FInstancedStruct> GetInput(const FName& OperantName);

		/** Return the pointer to store the ouput. */
		MUTABLERUNTIME_API TSharedPtr<const FInstancedStruct>& GetOutput();
		
	private:
		TMap<const FName, TSharedPtr<const FInstancedStruct>> Inputs;

		TSharedPtr<const FInstancedStruct> Output = nullptr;
	};
	

	/** External Operation Base class.
	 *
	 * All External Operations must inherit from this class.
	 *
	 * Due to Mutable being a Pure Functional VM, all operations must not store information (no members, globals, statics...).
	 * Furthermore, due to cache, given the same inputs an operation must always produce the same output (no randomness).
	 *
	 * An operation can have UProperty members but they are considered constants (they are copied when compiling and must not be modified at runtime).
	 * UProperties marked as Visible/EditAnywhere are automatically shown in the Node Details panel. */
	USTRUCT()
	struct FExternalOperation
	{
		GENERATED_BODY()
		
		virtual ~FExternalOperation() = default;

		/** Name of the operation. */
		virtual FName GetName() const { return {}; }

		/** Version of the operation. If it differs from the compiled one, it will automatically trigger a compilation. */
		virtual uint32 GetVersion() const { return 0; }
		
		/** Static. It must always return the same inputs. */
		virtual TArray<TPair<FName, const UScriptStruct*>> GetInputs() const { return {}; }

		/** Static. It must always return the same output. */
		virtual TPair<FName, const UScriptStruct*> GetOutput() const { return {}; }

		/** This function must be pure functional (same inputs, same output). */
		virtual void Evaluate(FContext& Context) const {}
	};
}