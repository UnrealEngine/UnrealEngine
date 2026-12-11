// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Templates/SharedPointer.h"

// PropertyEditor
#include "IPropertyTypeCustomization.h"

class FDetailWidgetRow;
class IDetailChildrenBuilder;
class IPropertyHandle;

/**
 * Type customization for FCharacterTattooBuilderSurfaceConfig: CanonicalBody is a combo of the keys of the same surface's
 * SourceMeshByBody (meta=(GetOptions=...) resolves against the owning config, which doesn't know which surface is edited), and
 * CanvasLabels is preceded by a read-only preview of the labels over a guide texture picked from GuideTextures.
 */
class FCharacterTattooBuilderSurfaceConfigCustomization : public IPropertyTypeCustomization
{
public:
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	//~Begin IPropertyTypeCustomization interface
	virtual void CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	//~End IPropertyTypeCustomization interface

private:
	/**
	 * Adds the label preview row: guide / label form / mesh options over a canvas with the surface's labels, laid out as the tool's
	 * UV canvas does.
	 */
	static void AddLabelPreview(const TSharedRef<IPropertyHandle>& InStructPropertyHandle, IDetailChildrenBuilder& ChildBuilder);
};
