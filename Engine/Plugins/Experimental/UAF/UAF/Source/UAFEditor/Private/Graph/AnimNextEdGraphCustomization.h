// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IDetailCustomization.h"
#include "IPropertyTypeCustomization.h"

class URigVMPin;
class IDetailCategoryBuilder;
class UAnimNextEdGraphNode;
class FRigVMGraphDetailCustomizationImpl;

namespace UE::Workspace
{
	class IWorkspaceEditor;
}

namespace UE::UAF::Editor
{
	class FAnimNextEditorModule;
}

namespace UE::UAF::Editor
{

class FAnimNextEdGraphCustomization : public IDetailCustomization
{
private:
	struct FPrivateToken { explicit FPrivateToken() = default; };

	FAnimNextEdGraphCustomization() = default;

public:
	explicit FAnimNextEdGraphCustomization(FPrivateToken)
		: FAnimNextEdGraphCustomization()
	{
	}

private:
	// IDetailCustomization interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;

	friend class FAnimNextEditorModule;

	TSharedPtr<FRigVMGraphDetailCustomizationImpl> RigVMGraphDetailCustomizationImpl;
};

}
