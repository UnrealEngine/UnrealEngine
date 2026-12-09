// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Debug/CameraDebugBlock.h"

#include "Debug/CameraDebugRenderer.h"
#include "Debug/CameraDebugColors.h"

#ifdef WITH_SLATEIM
	#include "SlateIM.h"
	#include "Styling/SlateColor.h"
#endif

#if UE_GAMEPLAY_CAMERAS_DEBUG

namespace UE::Cameras
{

bool FCameraDebugBlockDrawParams::IsCategoryActive(const FString& InCategory) const
{
	return ActiveCategories.Contains(InCategory);
}

UE_GAMEPLAY_CAMERAS_DEFINE_RTTI(FCameraDebugBlock)

void FCameraDebugBlock::Attach(FCameraDebugBlock* InAttachment)
{
	Attachments.Add(InAttachment);
}

void FCameraDebugBlock::AddChild(FCameraDebugBlock* InChild)
{
	Children.Add(InChild);
}


void FCameraDebugBlock::DebugDraw(const FCameraDebugBlockDrawParams& Params, FCameraDebugRenderer& Renderer)
{
	Renderer.ResetVisitFlags();

	OnDebugDraw(Params, Renderer);
	
	ECameraDebugDrawVisitFlags VisitFlags = Renderer.GetVisitFlags();

	// Attachments can render on the same line as this debug block so we call DebugDraw directly on them.
	if (!EnumHasAnyFlags(VisitFlags, ECameraDebugDrawVisitFlags::SkipAttachedBlocks) && !Attachments.IsEmpty())
	{
		for (FCameraDebugBlock* Attachment : Attachments)
		{
			Attachment->DebugDraw(Params, Renderer);
		}
	}

	// Children should always render on lines below so we need to make sure we're on a new line for
	// the remainder of this function. The call to AddIndent() below will flush any pending text and 
	// add this new line automatically, but we need to add the optional new line ourselves if we
	// happen to skip this next section.
	//
	if (!EnumHasAnyFlags(VisitFlags, ECameraDebugDrawVisitFlags::SkipChildrenBlocks) && !Children.IsEmpty())
	{
		Renderer.AddIndent();

		for (FCameraDebugBlock* Child : Children)
		{
			Child->DebugDraw(Params, Renderer);
		}

		Renderer.RemoveIndent();
	}
	else
	{
		Renderer.NewLine(true);
	}

	OnPostDebugDraw(Params, Renderer);
}

#ifdef WITH_SLATEIM

void FCameraDebugBlock::DebugSlateIMDraw(const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& SlateIMAdapter)
{
	if (HasCustomDebugSlateIMDraw())
	{
		OnDebugSlateIMDraw(Params, SlateIMAdapter);
	}
	else
	{
		OnDebugSlateIMDraw_DefaultImplementation(Params, SlateIMAdapter);
	}
}

void FCameraDebugBlock::DebugSlateIMDrawChildren(const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& Adapter)
{
	// Render attachments
	for (FCameraDebugBlock* Attachment : Attachments)
	{
		Attachment->DebugSlateIMDraw(Params, Adapter);
	}

	if (Children.Num() > 0)
	{
		Adapter.RawTableRow(TEXT("Children"), TEXT(""), TEXT(""));

		if (SlateIM::BeginTableRowChildren())
		{
			// Render children
			for (FCameraDebugBlock* Child : Children)
			{
				Child->DebugSlateIMDraw(Params, Adapter);
			}
		}
		SlateIM::EndTableRowChildren();
	}
}

void FCameraDebugBlock::OnDebugSlateIMDraw_DefaultImplementation(const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& Adapter)
{
	const FCameraObjectTypeRegistry& TypeRegistry = FCameraObjectTypeRegistry::Get();
	const FName TypeName = TypeRegistry.GetTypeNameSafe(GetTypeID());

	if (TypeName != NAME_None)
	{
		Adapter.RawTableRow(TypeName.ToString(), TEXT(""), TEXT(""));
		if (SlateIM::BeginTableRowChildren())
		{
			DebugSlateIMDrawChildren(Params, Adapter);
		}
		SlateIM::EndTableRowChildren();		
	}
}

void FCameraSlateIMAdapter::Fill()
{
	SlateIM::Fill();
}

void FCameraSlateIMAdapter::Text(FStringView InText)
{
	SlateIM::Text(InText);
}

bool FCameraSlateIMAdapter::NextTableCell()
{
	return SlateIM::NextTableCell();
}

void FCameraSlateIMAdapter::BeginHorizontalStack()
{
	SlateIM::BeginHorizontalStack();
}

void FCameraSlateIMAdapter::EndHorizontalStack()
{
	SlateIM::EndHorizontalStack();
}

void FCameraSlateIMAdapter::Image(const FLinearColor& Color, const FVector2D& DesiredSize)
{
	SlateIM::Image(Color, DesiredSize);
}

bool FCameraSlateIMAdapter::BeginTableRowChildren()
{
	return SlateIM::BeginTableRowChildren();
}

void FCameraSlateIMAdapter::EndTableRowChildren()
{
	return SlateIM::EndTableRowChildren();
}

void FCameraSlateIMAdapter::TableRow(FStringView Name, TOptional<FColor> Color)
{
	if (SlateIM::NextTableCell())
	{
		Text(Name);
	}

	SlateIM::NextTableCell();
	SlateIM::NextTableCell();
}

void FCameraSlateIMAdapter::VariableTableRow(FStringView Name, FName Type, FStringView Value, TOptional<FColor> Color)
{
	const FSlateColor SlateColor = Color.IsSet() ? FSlateColor{Color.GetValue()} : FSlateColor::UseForeground();

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(Name, SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		if (Type != NAME_None)
		{
			SlateIM::Text(Type.ToString(), SlateColor);
		}
	}

	if (SlateIM::NextTableCell())
	{
		if (!Value.IsEmpty())
		{
			SlateIM::Text(Value, SlateColor);
		}
	}
}

void FCameraSlateIMAdapter::RawTableRow(FStringView Name, FStringView Type, FStringView Value, TOptional<FColor> Color)
{
	const FSlateColor SlateColor = Color.IsSet() ? FSlateColor{ Color.GetValue() } : FSlateColor::UseForeground();

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(Name, SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		if (!Type.IsEmpty())
		{
			SlateIM::Text(Type, SlateColor);
		}		
	}

	if (SlateIM::NextTableCell())
	{
		if (!Value.IsEmpty())
		{
			SlateIM::Text(Value, SlateColor);
		}		
	}
}

void FCameraSlateIMAdapter::TitleRow(FStringView Name)
{
	const FCameraDebugColors& Colors = FCameraDebugColors::Get();
	RawTableRow(Name, TEXT(""), TEXT(""), Colors.Title);
}

void FCameraSlateIMAdapter::TableRow(FStringView Name, FStringView Value, TOptional<FColor> Color)
{
	const FSlateColor SlateColor = Color.IsSet() ? FSlateColor{ Color.GetValue() } : FSlateColor::UseForeground();

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(Name, SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(TEXT("string"), SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		if (!Value.IsEmpty())
		{
			SlateIM::Text(Value, SlateColor);
		}
	}
}

void FCameraSlateIMAdapter::TableRow(FStringView Name, float Value, TOptional<FColor> Color)
{
	const FSlateColor SlateColor = Color.IsSet() ? FSlateColor{ Color.GetValue() } : FSlateColor::UseForeground();

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(Name, SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(TEXT("float"), SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		const FString StringValue = LexToString(Value);
		if (!StringValue.IsEmpty())
		{
			SlateIM::Text(StringValue, SlateColor);
		}
	}
}

void FCameraSlateIMAdapter::TableRow(FStringView Name, double Value, TOptional<FColor> Color /*= NullOpt*/)
{
	const FSlateColor SlateColor = Color.IsSet() ? FSlateColor{ Color.GetValue() } : FSlateColor::UseForeground();

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(Name, SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(TEXT("double"), SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		const FString StringValue = LexToString(Value);
		if (!StringValue.IsEmpty())
		{
			SlateIM::Text(StringValue, SlateColor);
		}
	}
}

void FCameraSlateIMAdapter::TableRow(FStringView Name, const FVector2f& Value, TOptional<FColor> Color/* = NullOpt*/)
{
	const FSlateColor SlateColor = Color.IsSet() ? FSlateColor{ Color.GetValue() } : FSlateColor::UseForeground();

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(Name, SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(TEXT("vector2f"), SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		const FString StringValue = Value.ToString();
		if (!StringValue.IsEmpty())
		{
			SlateIM::Text(StringValue, SlateColor);
		}
	}
}

void FCameraSlateIMAdapter::TableRow(FStringView Name, const FVector2D& Value, TOptional<FColor> Color/* = NullOpt*/)
{
	const FSlateColor SlateColor = Color.IsSet() ? FSlateColor{ Color.GetValue() } : FSlateColor::UseForeground();

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(Name, SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(TEXT("vector2d"), SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		const FString StringValue = Value.ToString();
		if (!StringValue.IsEmpty())
		{
			SlateIM::Text(StringValue, SlateColor);
		}
	}
}

void FCameraSlateIMAdapter::TableRow(FStringView Name, const FVector3f& Value, TOptional<FColor> Color/* = NullOpt*/)
{
	const FSlateColor SlateColor = Color.IsSet() ? FSlateColor{ Color.GetValue() } : FSlateColor::UseForeground();

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(Name, SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(TEXT("vector3f"), SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		const FString StringValue = Value.ToString();
		if (!StringValue.IsEmpty())
		{
			SlateIM::Text(StringValue, SlateColor);
		}
	}
}

void FCameraSlateIMAdapter::TableRow(FStringView Name, const FVector3d& Value, TOptional<FColor> Color/* = NullOpt*/)
{
	const FSlateColor SlateColor = Color.IsSet() ? FSlateColor{ Color.GetValue() } : FSlateColor::UseForeground();

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(Name, SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(TEXT("vector3d"), SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		const FString StringValue = Value.ToString();
		if (!StringValue.IsEmpty())
		{
			SlateIM::Text(StringValue, SlateColor);
		}
	}
}

void FCameraSlateIMAdapter::TableRow(FStringView Name, const FRotator& Value, TOptional<FColor> Color/* = NullOpt*/)
{
	const FSlateColor SlateColor = Color.IsSet() ? FSlateColor{ Color.GetValue() } : FSlateColor::UseForeground();

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(Name, SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(TEXT("rotation"), SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		const FString StringValue = Value.ToString();
		if (!StringValue.IsEmpty())
		{
			SlateIM::Text(StringValue, SlateColor);
		}
	}
}

void FCameraSlateIMAdapter::TableRow(FStringView Name, const FLinearColor& Value, TOptional<FColor> Color /*= NullOpt*/)
{
	const FSlateColor SlateColor = Color.IsSet() ? FSlateColor{ Color.GetValue() } : FSlateColor::UseForeground();

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(Name, SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(TEXT("linearcolor"), SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		const FString StringValue = Value.ToString();
		if (!StringValue.IsEmpty())
		{
			SlateIM::Text(StringValue, SlateColor);
		}
	}
}

void FCameraSlateIMAdapter::TableRow(FStringView Name, uint32 Value, TOptional<FColor> Color)
{
	const FSlateColor SlateColor = Color.IsSet() ? FSlateColor{ Color.GetValue() } : FSlateColor::UseForeground();

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(Name, SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(TEXT("uint32"), SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		const FString StringValue = LexToString(Value);
		if (!StringValue.IsEmpty())
		{
			SlateIM::Text(StringValue, SlateColor);
		}
	}
}

void FCameraSlateIMAdapter::TableRow(FStringView Name, int32 Value, TOptional<FColor> Color)
{
	const FSlateColor SlateColor = Color.IsSet() ? FSlateColor{ Color.GetValue() } : FSlateColor::UseForeground();

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(Name, SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(TEXT("int32"), SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		const FString StringValue = LexToString(Value);
		if (!StringValue.IsEmpty())
		{
			SlateIM::Text(StringValue, SlateColor);
		}
	}
}

void FCameraSlateIMAdapter::TableRow(FStringView Name, bool Value, TOptional<FColor> Color)
{
	const FSlateColor SlateColor = Color.IsSet() ? FSlateColor{ Color.GetValue() } : FSlateColor::UseForeground();

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(Name, SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		SlateIM::Text(TEXT("bool"), SlateColor);
	}

	if (SlateIM::NextTableCell())
	{
		if (Value)
		{
			SlateIM::Text(TEXT("true"), SlateColor);
		}
		else
		{
			SlateIM::Text(TEXT("false"), SlateColor);
		}
	}
}

#endif // #ifdef WITH_SLATEIM


void FCameraDebugBlock::Serialize(FArchive& Ar)
{
	OnSerialize(Ar);
}

}  // namespace UE::Cameras

#endif  // UE_GAMEPLAY_CAMERAS_DEBUG

