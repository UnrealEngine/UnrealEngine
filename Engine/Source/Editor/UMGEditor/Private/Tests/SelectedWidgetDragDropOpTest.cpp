// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DragDrop/SelectedWidgetDragDropOp.h"
#include "IUMGDesigner.h"
#include "Misc/AutomationTest.h"
#include "WidgetBlueprintEditor.h"
#include "WidgetReference.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::UMGEditor::Tests::Private::SelectedWidgetDragDropOp
{
	/** Designer that only counts the PopDesignerMessage calls. */
	class FDesignerStub final : public IUMGDesigner
	{
	public:
		explicit FDesignerStub(int32& InPopCount)
			: PopCount(InPopCount)
		{
		}

		virtual float GetPreviewScale() const override { return 1.0f; }
		virtual const TSet<FWidgetReference>& GetSelectedWidgets() const override { return SelectedWidgets; }
		virtual FWidgetReference GetSelectedWidget() const override { return FWidgetReference(); }
		virtual ETransformMode::Type GetTransformMode() const override { return ETransformMode::Layout; }
		virtual FGeometry GetDesignerGeometry() const override { return FGeometry(); }
		virtual bool GetWidgetGeometry(const FWidgetReference& Widget, FGeometry& Geometry) const override { return false; }
		virtual bool GetWidgetGeometry(const UWidget* PreviewWidget, FGeometry& Geometry) const override { return false; }
		virtual FGeometry MakeGeometryWindowLocal(const FGeometry& WidgetGeometry) const override { return WidgetGeometry; }
		virtual bool GetWidgetParentGeometry(const FWidgetReference& Widget, FGeometry& Geometry) const override { return false; }
		virtual void MarkDesignModifed(bool bRequiresRecompile) override {}
		virtual void PushDesignerMessage(const FText& Message) override {}
		virtual void PopDesignerMessage() override { ++PopCount; }

	private:
		int32& PopCount;
		TSet<FWidgetReference> SelectedWidgets;
	};
}

// A selected-widget drag op that shows a designer message pops it when it is destroyed.
// The designer view can be destroyed first (editor closed or rebuilt mid-drag); the op then calls nothing on it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FSelectedWidgetDragDropOpOutlivesDesignerTest,
	"Editor.UMG.DragDrop.SelectedWidgetDragDropOp.OutlivesDesigner",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSelectedWidgetDragDropOpOutlivesDesignerTest::RunTest(const FString& Parameters)
{
	using UE::UMGEditor::Tests::Private::SelectedWidgetDragDropOp::FDesignerStub;

	int32 PopCount = 0;

	// Designer alive when the op is destroyed: the message is popped.
	{
		TSharedRef<FDesignerStub> Designer = MakeShared<FDesignerStub>(PopCount);
		TSharedPtr<FSelectedWidgetDragDropOp> DragOp = FSelectedWidgetDragDropOp::New(TSharedPtr<FWidgetBlueprintEditor>(), Designer, TArray<FSelectedWidgetDragDropOp::FDraggingWidgetReference>());
		DragOp->bShowingMessage = true;
		DragOp.Reset();
		TestEqual(TEXT("The designer message is popped when the designer is alive"), PopCount, 1);
	}

	// Designer destroyed before the op: nothing is called on it.
	{
		TSharedPtr<FDesignerStub> Designer = MakeShared<FDesignerStub>(PopCount);
		TSharedPtr<FSelectedWidgetDragDropOp> DragOp = FSelectedWidgetDragDropOp::New(TSharedPtr<FWidgetBlueprintEditor>(), Designer.ToSharedRef(), TArray<FSelectedWidgetDragDropOp::FDraggingWidgetReference>());
		DragOp->bShowingMessage = true;
		Designer.Reset();
		DragOp.Reset();
		TestEqual(TEXT("A destroyed designer is not called"), PopCount, 1);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
