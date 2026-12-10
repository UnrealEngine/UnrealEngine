// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "Delegates/IDelegateInstance.h"
#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

class FCurveEditor;
class FExtender;
class FUICommandList;
class ICurveEditorExtension;
class ICurveEditorToolExtension;

namespace UE::CurveEditorTools
{
class ICurveEditorLatticeTool;

class FCurveEditorToolsModule : public IModuleInterface, public TSharedFromThis<FCurveEditorToolsModule>
{
public:

	/** @return The CurveEditorTools module, or nullptr if it is not loaded. */
	static FCurveEditorToolsModule* GetIfLoaded();

	// IModuleInterface
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	// ~IModuleInterface

	/** Lattice tools register while they exist so FindLatticeTool can tell them apart from other tool extensions. */
	void RegisterLatticeTool(ICurveEditorLatticeTool& InLatticeTool);
	void UnregisterLatticeTool(ICurveEditorLatticeTool& InLatticeTool);
	/** @return The registered Lattice tool among InCurveEditor's tool extensions, or nullptr if it has none. */
	ICurveEditorLatticeTool* FindLatticeTool(const FCurveEditor& InCurveEditor) const;

private:
	static TSharedRef<ICurveEditorExtension> CreateFocusExtension(TWeakPtr<FCurveEditor> InCurveEditor);
	static TSharedRef<ICurveEditorExtension> CreateTweenExtension(TWeakPtr<FCurveEditor> InCurveEditor);
	static TUniquePtr<ICurveEditorToolExtension> CreateTransformToolExtension(TWeakPtr<FCurveEditor> InCurveEditor);
	static TUniquePtr<ICurveEditorToolExtension> CreateRetimeToolExtension(TWeakPtr<FCurveEditor> InCurveEditor);
	static TUniquePtr<ICurveEditorToolExtension> CreateMultiScaleToolExtension(TWeakPtr<FCurveEditor> InCurveEditor);
	static TUniquePtr<ICurveEditorToolExtension> CreateLatticeToolExtensions(TWeakPtr<FCurveEditor> InCurveEditor);

protected:
	TSharedRef<FExtender> ExtendCurveEditorToolbarMenu(const TSharedRef<FUICommandList> CommandList);


private:
	FDelegateHandle FocusExtensionsHandle;
	FDelegateHandle TweenExtensionHandle;

	FDelegateHandle TransformToolHandle;
	FDelegateHandle RetimeToolHandle;
	FDelegateHandle MultiScaleToolHandle;
	FDelegateHandle LatticeToolHandle;

	/** Every Lattice tool that exists. Tool extensions carry no type information, so FindLatticeTool identifies them by address. */
	TSet<ICurveEditorLatticeTool*> LatticeTools;
};
}
