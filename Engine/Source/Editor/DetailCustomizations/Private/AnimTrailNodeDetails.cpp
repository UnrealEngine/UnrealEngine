// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimTrailNodeDetails.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "PropertyHandle.h"

#define LOCTEXT_NAMESPACE "FAnimTrailNodeDetails"

/////////////////////////////////////////////////////////////////////////

TSharedRef<IDetailCustomization> FAnimTrailNodeDetails::MakeInstance()
{
	return MakeShareable( new FAnimTrailNodeDetails );
}

void FAnimTrailNodeDetails::CustomizeDetails( IDetailLayoutBuilder& DetailBuilder )
{
	// The relaxation curve is marked CustomizeProperty, so the anim graph node details leave it to this customization. Use the
	// standard curve property row, which (unlike a bare curve editor) includes the External Curve option and the curve editor's
	// pop-out window.
	TSharedPtr<IPropertyHandle> TrailRelaxCurveHandle = DetailBuilder.GetProperty("Node.TrailRelaxationSpeed");
	if (TrailRelaxCurveHandle.IsValid() && TrailRelaxCurveHandle->IsValidHandle())
	{
		DetailBuilder.EditCategory("Trail").AddProperty(TrailRelaxCurveHandle);
	}
}

#undef LOCTEXT_NAMESPACE
