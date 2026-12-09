// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Core/CameraObjectRtti.h"
#include "CoreTypes.h"
#include "GameplayCameras.h"

#ifdef WITH_SLATEIM

	#include "Concepts/Enum.h"
	#include "Templates/UnrealTypeTraits.h"
	#include "Camera/CameraTypes.h"
	#include "Containers/UnrealString.h"
	#include "Engine/EngineTypes.h"

	#include "Math/Color.h"
	#include "Math/Vector.h"
	#include "Math/Vector2D.h"
	#include "Math/Rotator.h"

	#include <type_traits>

#endif // #ifdef WITH_SLATEIM

#if UE_GAMEPLAY_CAMERAS_DEBUG

class FArchive;
class UObject;

namespace UE::Cameras
{

class FCameraDebugRenderer;
class FCameraDebugBlock;

/**
 * Parameter structure for debug block drawing.
 */
struct FCameraDebugBlockDrawParams
{
	/** The list of active debug categories. */
	TSet<FString> ActiveCategories;

	GAMEPLAYCAMERAS_API bool IsCategoryActive(const FString& InCategory) const;
};

#ifdef WITH_SLATEIM

/** Params for drawing SlateIM debug UI */
struct FCameraDebugDrawSlateIMParams
{
	bool bShowVariableIDs = true;
};

/** Contains helper functions for using SlateIM, so we don't need to force users of GameplayCameras to link with SlateIM */
struct FCameraSlateIMAdapter
{
	GAMEPLAYCAMERAS_API static void Fill();
	GAMEPLAYCAMERAS_API static void Text(FStringView InText);

	GAMEPLAYCAMERAS_API static bool NextTableCell();
	GAMEPLAYCAMERAS_API static void RawTableRow(FStringView Name, FStringView Type, FStringView Value, TOptional<FColor> Color = NullOpt);
	GAMEPLAYCAMERAS_API static void TitleRow(FStringView Name);
	GAMEPLAYCAMERAS_API static void TableRow(FStringView Name, TOptional<FColor> Color = NullOpt);
	GAMEPLAYCAMERAS_API static void TableRow(FStringView Name, FStringView Value, TOptional<FColor> Color = NullOpt);
	GAMEPLAYCAMERAS_API static void TableRow(FStringView Name, float Value, TOptional<FColor> Color = NullOpt);
	GAMEPLAYCAMERAS_API static void TableRow(FStringView Name, double Value, TOptional<FColor> Color = NullOpt);
	GAMEPLAYCAMERAS_API static void TableRow(FStringView Name, const FVector2f& Value, TOptional<FColor> Color = NullOpt);
	GAMEPLAYCAMERAS_API static void TableRow(FStringView Name, const FVector2D& Value, TOptional<FColor> Color = NullOpt);
	GAMEPLAYCAMERAS_API static void TableRow(FStringView Name, const FVector3f& Value, TOptional<FColor> Color = NullOpt);
	GAMEPLAYCAMERAS_API static void TableRow(FStringView Name, const FVector3d& Value, TOptional<FColor> Color = NullOpt);
	GAMEPLAYCAMERAS_API static void TableRow(FStringView Name, const FRotator& Value, TOptional<FColor> Color = NullOpt);
	GAMEPLAYCAMERAS_API static void TableRow(FStringView Name, const FLinearColor& Value, TOptional<FColor> Color = NullOpt);
	GAMEPLAYCAMERAS_API static void TableRow(FStringView Name, uint32 Value, TOptional<FColor> Color = NullOpt);
	GAMEPLAYCAMERAS_API static void TableRow(FStringView Name, int32 Value, TOptional<FColor> Color = NullOpt);
	GAMEPLAYCAMERAS_API static void TableRow(FStringView Name, bool Value, TOptional<FColor> Color = NullOpt);

	template <UE::CEnum TEnumType>
	static void TableRow(FStringView Name, TEnumType Value, TOptional<FColor> Color = NullOpt)
	{
		UEnum* EnumType = StaticEnum<TEnumType>();
		RawTableRow(Name, EnumType->GetName(), EnumType->GetNameStringByValue(static_cast<int64>(Value)));
	}

	GAMEPLAYCAMERAS_API static void VariableTableRow(FStringView Name, FName Type, FStringView Value, TOptional<FColor> Color = NullOpt);

	GAMEPLAYCAMERAS_API static void BeginHorizontalStack();
	GAMEPLAYCAMERAS_API static void EndHorizontalStack();

	GAMEPLAYCAMERAS_API static void Image(const FLinearColor& Color, const FVector2D& DesiredSize);

	GAMEPLAYCAMERAS_API static bool BeginTableRowChildren();
	GAMEPLAYCAMERAS_API static void EndTableRowChildren();
};

#endif // #ifdef WITH_SLATEIM

/**
 * Metadata for a debug block's member field.
 * This is mostly used for auto-serialization of debugging info.
 */
struct FCameraDebugBlockField
{
	virtual ~FCameraDebugBlockField() = default;
	virtual void SerializeField(FCameraDebugBlock* This, FArchive& Ar) = 0;

#ifdef WITH_SLATEIM
	virtual void DrawSlateIMTableRowForField(FCameraDebugBlock* DebugBlock, const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& Adapter) = 0;
#endif // #ifdef WITH_SLATEIM

	FName FieldName;
	uint16 FieldIndex = 0;
	uint16 FieldOffset = 0;
};

template<typename FieldType>
struct TCameraDebugBlockField;

#ifdef WITH_SLATEIM

// Helpers to automatically create SlateIM table rows for debug blocks that use UE_DECLARE_CAMERA_DEBUG_BLOCK_FIELD
// Ideally you'll want to create your own custom OnDebugSlateIMDraw function for best results, but this at least provides a reasonable default
namespace Internal
{
	template <typename FieldType, template <typename TFieldType> typename TDerived>
	struct TCameraDebugBlockFieldWidgetHelperBase
	{
		using Derived = TDerived<FieldType>;

		static void ToSlateIMTableRow(FCameraDebugBlock* DebugBlock, const TCameraDebugBlockField<FieldType>& Field, const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& Adapter)
		{
			const FieldType& Value = Field.GetFieldValue(DebugBlock);
			SlateIMTableRow(Field.FieldName.ToString(), Value, Params, Adapter);
		}

		static void SlateIMTableRow(const FStringView FieldName, const FieldType& Value, const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& Adapter)
		{
			if (Adapter.NextTableCell())
			{
				Adapter.Fill();
				Adapter.Text(FieldName);
			}

			if (Adapter.NextTableCell())
			{
				const FString FieldTypeName = Derived::GetFieldTypeName();
				if (FieldTypeName.Len() > 0)
				{
					Adapter.Fill();
					Adapter.Text(FieldTypeName);
				}				
			}

			if (Adapter.NextTableCell())
			{
				const FString ValueString = Derived::ValueToString(Value);
				if (ValueString.Len() > 0)
				{
					Adapter.Fill();
					Adapter.Text(ValueString);
				}				
			}
		}
	};

	template <typename FieldType>
	struct TCameraDebugBlockFieldWidgetHelper : public TCameraDebugBlockFieldWidgetHelperBase<FieldType, TCameraDebugBlockFieldWidgetHelper>
	{
		static FString GetFieldTypeName()
		{
			if constexpr (std::is_enum_v<FieldType>)
			{
				return StaticEnum<FieldType>()->GetName();
			}
			else
			{
				return "";
			}			
		}

		static FString ValueToString(const FieldType& Value)
		{
			if constexpr (std::is_enum_v<FieldType>)
			{
				return StaticEnum<FieldType>()->GetNameStringByValue(static_cast<int64>(Value));
			}
			else
			{
				return "";
			}		
		}
	};
}

#endif // #ifdef WITH_SLATEIM

/**
 * Templated version of the debug block field.
 */
template<typename FieldType>
struct TCameraDebugBlockField : FCameraDebugBlockField
{
	TCameraDebugBlockField(const FName& InName, uint16 InOffset) 
	{
		FieldName = InName;
		FieldOffset = InOffset;
	}

	virtual void SerializeField(FCameraDebugBlock* This, FArchive& Ar) override
	{
		FieldType* Value = reinterpret_cast<FieldType*>(reinterpret_cast<uint8*>(This) + FieldOffset);
		Ar << (*Value);
	}

	FieldType& GetFieldValue(FCameraDebugBlock* This) const
	{
		FieldType* ValuePtr = reinterpret_cast<FieldType*>(reinterpret_cast<uint8*>(This) + FieldOffset);
		return *ValuePtr;
	}

#ifdef WITH_SLATEIM
	virtual void DrawSlateIMTableRowForField(FCameraDebugBlock* DebugBlock, const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& Adapter) override
	{
		Internal::TCameraDebugBlockFieldWidgetHelper<FieldType>::ToSlateIMTableRow(DebugBlock, *this, Params, Adapter);
	}
#endif // #ifdef WITH_SLATEIM
};

/**
 * Debug drawing structure responsible for displaying information about some aspect
 * of the camera system evaluation. For instance, there is generally one debug block
 * per camera node.
 */
class FCameraDebugBlock
{
	UE_GAMEPLAY_CAMERAS_DECLARE_RTTI_BASE(GAMEPLAYCAMERAS_API, FCameraDebugBlock)

public:

	virtual ~FCameraDebugBlock() = default;

	/** Attaches a block to this block. */
	GAMEPLAYCAMERAS_API void Attach(FCameraDebugBlock* InAttachment);
	/** Gets the list of blocks attached to this block. */
	TArrayView<FCameraDebugBlock*> GetAttachments() { return Attachments; }

	/** Adds a child block to this block. */
	GAMEPLAYCAMERAS_API void AddChild(FCameraDebugBlock* InChild);
	/** Gets the children of this block. */
	TArrayView<FCameraDebugBlock*> GetChildren() { return Children; }

	/** Called to let this block display its information on screen. */
	GAMEPLAYCAMERAS_API void DebugDraw(const FCameraDebugBlockDrawParams& Params, FCameraDebugRenderer& Renderer);

	#ifdef WITH_SLATEIM

		/** Called to let this block display its information using SlateIM */
		GAMEPLAYCAMERAS_API void DebugSlateIMDraw(const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& Adapter);

		/** Called to draw children of this node in SlateIM */
		GAMEPLAYCAMERAS_API void DebugSlateIMDrawChildren(const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& Adapter);

	#endif // #ifdef WITH_SLATEIM

	/** Serializes this debug block into a buffer, for recording/replaying purposes. */
	GAMEPLAYCAMERAS_API void Serialize(FArchive& Ar);

protected:

	/** Called to let this block display its information on screen. */
	virtual void OnDebugDraw(const FCameraDebugBlockDrawParams& Params, FCameraDebugRenderer& Renderer) {}
#ifdef WITH_SLATEIM
	/** Does this debug block have a custom implementation of OnDebugSlateIMDraw? If not, the system will use  OnDebugSlateIMDraw_DefaultImplementation */
	virtual bool HasCustomDebugSlateIMDraw() const { return false; }
	/** Internal implementation that triggers the default draw behavior if not explicitly overriden */
	GAMEPLAYCAMERAS_API virtual void OnDebugSlateIMDraw_DefaultImplementation(const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& Adapter);
	/** Called to let this block display its information using SlateIM */
	virtual void OnDebugSlateIMDraw(const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& Adapter) {}
#endif // #ifdef WITH_SLATEIM
	/** Called after attached and children blocks' debug draw. */
	virtual void OnPostDebugDraw(const FCameraDebugBlockDrawParams& Params, FCameraDebugRenderer& Renderer) {}

	/** Serializes this debug block into a buffer, for recording/replaying purposes. */
	virtual void OnSerialize(FArchive& Ar) {}

protected:

	using FStaticFieldArray = TArray<FCameraDebugBlockField*>;

	template<typename FieldType>
	static TCameraDebugBlockField<FieldType> CreateField(const FName& FieldName, uint16 FieldOffset)
	{
		return TCameraDebugBlockField<FieldType>{ FieldName, FieldOffset };
	}

	static int32 RegisterField(FCameraDebugBlockField* InField, FStaticFieldArray& InStaticFields)
	{
		InStaticFields.Add(InField);
		return InStaticFields.Num() - 1;
	}

private:

	using FRelatedDebugBlockArray = TArray<FCameraDebugBlock*>;
	FRelatedDebugBlockArray Attachments;
	FRelatedDebugBlockArray Children;
};

#ifdef WITH_SLATEIM

// Support for automatically converting debug blocks with fields to SlateIM table entries
// This functionality is used as a fallback in the case where the debug block does not explictly override OnDebugSlateIMDraw
namespace Internal
{
	template <>
	struct TCameraDebugBlockFieldWidgetHelper<bool> : public TCameraDebugBlockFieldWidgetHelperBase<bool, TCameraDebugBlockFieldWidgetHelper>
	{
		static FString GetFieldTypeName()
		{
			return TEXT("bool");
		}

		static FString ValueToString(const bool& Value)
		{
			return Value ? TEXT("true") : TEXT("false");
		}
	};

	template <>
	struct TCameraDebugBlockFieldWidgetHelper<uint8> : public TCameraDebugBlockFieldWidgetHelperBase<uint8, TCameraDebugBlockFieldWidgetHelper>
	{
		static FString GetFieldTypeName()
		{
			return TEXT("uint8");
		}

		static FString ValueToString(const uint8& Value)
		{
			return TTypeToString<uint8>().ToString(Value);
		}
	};

	template <>
	struct TCameraDebugBlockFieldWidgetHelper<float> : public TCameraDebugBlockFieldWidgetHelperBase<float, TCameraDebugBlockFieldWidgetHelper>
	{
		static FString GetFieldTypeName()
		{
			return TEXT("float");
		}

		static FString ValueToString(const float& Value)
		{
			return TTypeToString<float>().ToString(Value);
		}
	};

	template <>
	struct TCameraDebugBlockFieldWidgetHelper<double> : public TCameraDebugBlockFieldWidgetHelperBase<double, TCameraDebugBlockFieldWidgetHelper>
	{
		static FString GetFieldTypeName()
		{
			return TEXT("double");
		}

		static FString ValueToString(const double& Value)
		{
			return TTypeToString<double>().ToString(Value);
		}
	};

	template <>
	struct TCameraDebugBlockFieldWidgetHelper<int32> : public TCameraDebugBlockFieldWidgetHelperBase<int32, TCameraDebugBlockFieldWidgetHelper>
	{
		static FString GetFieldTypeName()
		{
			return TEXT("int32");
		}

		static FString ValueToString(const int32& Value)
		{
			return TTypeToString<int32>().ToString(Value);
		}
	};

	template <>
	struct TCameraDebugBlockFieldWidgetHelper<uint32> : public TCameraDebugBlockFieldWidgetHelperBase<int32, TCameraDebugBlockFieldWidgetHelper>
	{
		static FString GetFieldTypeName()
		{
			return TEXT("uint32");
		}

		static FString ValueToString(const uint32& Value)
		{
			return TTypeToString<uint32>().ToString(Value);
		}
	};

	template <>
	struct TCameraDebugBlockFieldWidgetHelper<FString> : public TCameraDebugBlockFieldWidgetHelperBase<FString, TCameraDebugBlockFieldWidgetHelper>
	{
		static FString GetFieldTypeName()
		{
			return TEXT("string");
		}

		static FString ValueToString(const FString& Value)
		{
			return Value;
		}
	};

	template <>
	struct TCameraDebugBlockFieldWidgetHelper<FVector2d> : public TCameraDebugBlockFieldWidgetHelperBase<FVector2d, TCameraDebugBlockFieldWidgetHelper>
	{
		static FString GetFieldTypeName()
		{
			return TEXT("vector2d");
		}

		static FString ValueToString(const FVector2d& Value)
		{
			return Value.ToString();
		}
	};

	template <>
	struct TCameraDebugBlockFieldWidgetHelper<FVector3d> : public TCameraDebugBlockFieldWidgetHelperBase<FVector3d, TCameraDebugBlockFieldWidgetHelper>
	{
		static FString GetFieldTypeName()
		{
			return TEXT("vector3d");
		}

		static FString ValueToString(const FVector3d& Value)
		{
			return Value.ToString();
		}
	};

	template <>
	struct TCameraDebugBlockFieldWidgetHelper<FRotator3d> : public TCameraDebugBlockFieldWidgetHelperBase<FRotator3d, TCameraDebugBlockFieldWidgetHelper>
	{
		static FString GetFieldTypeName()
		{
			return TEXT("rotation");
		}

		static FString ValueToString(const FRotator3d& Value)
		{
			return Value.ToString();
		}
	};

	template <>
	struct TCameraDebugBlockFieldWidgetHelper<FLinearColor> : public TCameraDebugBlockFieldWidgetHelperBase<FLinearColor, TCameraDebugBlockFieldWidgetHelper>
	{
		static FString GetFieldTypeName()
		{
			return TEXT("linearcolor");
		}

		static FString ValueToString(const FLinearColor& Value)
		{
			return FString::Printf(TEXT("R:=%f, G:=%f, B:=%f, A:=%f"), Value.R, Value.G, Value.B, Value.A);
		}

		static void SlateIMTableRow(const FStringView FieldName, const FLinearColor& Value, const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& Adapter)
		{
			if (Adapter.NextTableCell())
			{
				Adapter.Fill();
				Adapter.Text(FieldName);
			}

			if (Adapter.NextTableCell())
			{
				Adapter.Fill();
				Adapter.Text(GetFieldTypeName());
			}

			if (Adapter.NextTableCell())
			{
				Adapter.Fill();
				Adapter.BeginHorizontalStack();
				{
					Adapter.Text(ValueToString(Value));
					Adapter.Image(Value, FVector2D{ 100.0, 50.0 });
				}
				Adapter.EndHorizontalStack();
			}

			if (Adapter.BeginTableRowChildren())
			{
				TCameraDebugBlockFieldWidgetHelper<double>::SlateIMTableRow(TEXT("Red"), Value.R, Params, Adapter);
				TCameraDebugBlockFieldWidgetHelper<double>::SlateIMTableRow(TEXT("Green"), Value.G, Params, Adapter);
				TCameraDebugBlockFieldWidgetHelper<double>::SlateIMTableRow(TEXT("Blue"), Value.B, Params, Adapter);
				TCameraDebugBlockFieldWidgetHelper<double>::SlateIMTableRow(TEXT("Alpha"), Value.A, Params, Adapter);
			}
			Adapter.EndTableRowChildren();
		}
	};

	template <typename FieldType>
	struct TCameraDebugBlockFieldWidgetHelper<TArray<FieldType>> : public TCameraDebugBlockFieldWidgetHelperBase<TArray<FieldType>, TCameraDebugBlockFieldWidgetHelper>
	{
		using ValueHelperType = TCameraDebugBlockFieldWidgetHelper<FieldType>;

		static FString GetFieldTypeName()
		{
			return FString::Printf(TEXT("array<%s>"), *ValueHelperType::GetFieldTypeName());
		}

		static FString ValueToString(const TArray<FieldType>& Value)
		{
			return FString::Printf(TEXT("array{ size=%d }"), Value.Num());
		}

		static void ToSlateIMTableRow(FCameraDebugBlock* DebugBlock, const TCameraDebugBlockField<TArray<FieldType>>& Field, const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& Adapter)
		{
			if (Adapter.NextTableCell())
			{
				Adapter.Text(Field.FieldName.ToString());
			}

			if (Adapter.NextTableCell())
			{
				Adapter.Text(GetFieldTypeName());
			}

			if (Adapter.NextTableCell())
			{
				const TArray<FieldType>& Value = Field.GetFieldValue(DebugBlock);
				Adapter.Text(ValueToString(Value));
			}

			if (Adapter.BeginTableRowChildren())
			{
				const TArray<FieldType>& ValueArray = Field.GetFieldValue(DebugBlock);
				for (int32 Index = 0, Count = ValueArray.Num(); Index < Count; ++Index)
				{
					const FieldType& Entry = ValueArray[Index];
					TCameraDebugBlockFieldWidgetHelper<FieldType>::SlateIMTableRow(TTypeToString<int32>().ToString(Index), Entry, Params, Adapter);
				}
			}
			Adapter.EndTableRowChildren();
		}
	};

	#define UE_INTERNAL_DECLARE_CAMERA_DEBUG_BLOCK_DEFAULT_SLATEIM_SUPPORT(ClassName)\
		virtual void OnDebugSlateIMDraw_DefaultImplementation(const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& Adapter) override\
		{\
			Super::OnDebugSlateIMDraw_DefaultImplementation(Params, Adapter);\
			for (FCameraDebugBlockField* StaticField : ClassName::GetStaticFields())\
			{\
				StaticField->DrawSlateIMTableRowForField(this, Params, Adapter);\
			}\
		}
}
#else
	#define UE_INTERNAL_DECLARE_CAMERA_DEBUG_BLOCK_DEFAULT_SLATEIM_SUPPORT(ClassName)
#endif // #ifdef WITH_SLATEIM

}  // namespace UE::Cameras

// Macros for defining debug blocks.
//
#define UE_DECLARE_CAMERA_DEBUG_BLOCK(ApiDeclSpec, ClassName)\
	UE_GAMEPLAY_CAMERAS_DECLARE_RTTI(ApiDeclSpec, ClassName, ::UE::Cameras::FCameraDebugBlock)

#define UE_DECLARE_CAMERA_DEBUG_BLOCK_EX(ApiDeclSpec, ClassName, BaseClassName)\
	UE_GAMEPLAY_CAMERAS_DECLARE_RTTI(ApiDeclSpec, ClassName, BaseClassName)

#define UE_DEFINE_CAMERA_DEBUG_BLOCK(ClassName)\
	UE_GAMEPLAY_CAMERAS_DEFINE_RTTI(ClassName)

#endif  // UE_GAMEPLAY_CAMERAS_DEBUG

#if UE_GAMEPLAY_CAMERAS_DEBUG

// Macros for defining "simple" debug blocks with primitive types as fields.
// This will setup debug block serialization automatically, compared to the macros
// above where you have to write your own OnSerialize().
//
// Example:
//
//     UE_DECLARE_CAMERA_DEBUG_BLOCK_START(MYMODULE_API, FMyDebugBlock)
//			UE_DECLARE_CAMERA_DEBUG_BLOCK_FIELD(float, Something)
//			UE_DECLARE_CAMERA_DEBUG_BLOCK_FIELD(bool, bSomethingElse)
//	   UE_DECLARE_CAMERA_DEBUG_BLOCK_END()
//
//	   UE_DEFINE_CAMERA_DEBUG_BLOCK_WITH_FIELDS(FMyDebugBlock)
//
// For SlateIM support, you can use UE_DECLARE_CAMERA_DEBUG_BLOCK_CUSTOM_SLATEIM_SUPPORT() if you want to implement your own custom OnDebugSlateIMDraw
// otherwise a default behavior will be used that will output the fields of the debug block to SlateIM as table entries
//
#define UE_DECLARE_CAMERA_DEBUG_BLOCK_START(ApiDeclSpec, ClassName)\
	class ClassName : public ::UE::Cameras::FCameraDebugBlock\
	{\
		UE_DECLARE_CAMERA_DEBUG_BLOCK(ApiDeclSpec, ClassName)\
	private:\
		using ThisClassName = ClassName;\
		static FStaticFieldArray& GetStaticFields()\
		{\
			static FStaticFieldArray StaticFields;\
			return StaticFields;\
		}\
	protected:\
		virtual void OnSerialize(FArchive& Ar) override\
		{\
			Super::OnSerialize(Ar);\
			for (FCameraDebugBlockField* StaticField : ClassName::GetStaticFields())\
			{\
				StaticField->SerializeField(this, Ar);\
			}\
		}\
		UE_INTERNAL_DECLARE_CAMERA_DEBUG_BLOCK_DEFAULT_SLATEIM_SUPPORT(ClassName)\
	private:

#define UE_DECLARE_CAMERA_DEBUG_BLOCK_FIELD(FieldType, FieldName)\
	public:\
		FieldType FieldName;\
	private:\
		inline static PTRINT Get##FieldName##Offset() { return (PTRINT)(&(((ThisClassName*)0)->FieldName)); }\
		inline static TCameraDebugBlockField<FieldType>* Get##FieldName##Field()\
		{\
			using FField = TCameraDebugBlockField<FieldType>;\
			static FField StaticField = CreateField<FieldType>(TEXT(#FieldName), Get##FieldName##Offset());\
			return &StaticField;\
		}\
		inline static const int32 FieldName##FieldIndex = RegisterField(Get##FieldName##Field(), GetStaticFields());

// UE_DECLARE_CAMERA_DEBUG_BLOCK_CUSTOM_SLATEIM_SUPPORT()
#ifdef WITH_SLATEIM
	#define UE_DECLARE_CAMERA_DEBUG_BLOCK_CUSTOM_SLATEIM_SUPPORT()\
		protected:\
			virtual bool HasCustomDebugSlateIMDraw() const override { return true; }\
			virtual void OnDebugSlateIMDraw(const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& Adapter) override;\
		private:
#else
	#define UE_DECLARE_CAMERA_DEBUG_BLOCK_CUSTOM_SLATEIM_SUPPORT()
#endif
//

#define UE_DECLARE_CAMERA_DEBUG_BLOCK_END()\
		virtual void OnDebugDraw(const FCameraDebugBlockDrawParams& Params, FCameraDebugRenderer& Renderer) override;\
	};

#define UE_DEFINE_CAMERA_DEBUG_BLOCK_WITH_FIELDS(ClassName)\
	UE_DEFINE_CAMERA_DEBUG_BLOCK(ClassName)\

#else  // UE_GAMEPLAY_CAMERAS_DEBUG

// Empty macros for shipping builds.
//
#define UE_DECLARE_CAMERA_DEBUG_BLOCK_START(ApiDeclSpec, ClassName)
#define UE_DECLARE_CAMERA_DEBUG_BLOCK_FIELD(FieldType, FieldName)
#define UE_DECLARE_CAMERA_DEBUG_BLOCK_CUSTOM_SLATEIM_SUPPORT(ClassName)
#define UE_DECLARE_CAMERA_DEBUG_BLOCK_END()
#define UE_DEFINE_CAMERA_DEBUG_BLOCK_WITH_FIELDS(ClassName)

#endif  // UE_GAMEPLAY_CAMERAS_DEBUG

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0
#include "Templates/IsEnum_DeprecatedIncludeOrder.h"
#endif
