// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "FastUpdate/SlateInvalidationRootHandle.h"
#include "FastUpdate/SlateInvalidationWidgetList.h"
#include "FastUpdate/WidgetProxy.h"
#include "Templates/UniquePtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SUserWidget.h"

namespace UE::SlateCore::Tests::WidgetTick
{
	// Widgets without a Tick override.

	class SLeafWithoutTick : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SLeafWithoutTick) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}

		virtual FVector2D ComputeDesiredSize(float) const override
		{
			return FVector2D(10.0, 10.0);
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			return LayerId;
		}
	};

	class SCompoundWithoutTick : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SCompoundWithoutTick) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}
	};

	// SLeafWithoutTick::Tick and SCompoundWithoutTick::Tick name SWidget::Tick, so the type check in TSlateDecl disables ticking.
	static_assert(std::is_same_v<decltype(&SLeafWithoutTick::Tick), decltype(&SWidget::Tick)>);
	static_assert(std::is_same_v<decltype(&SCompoundWithoutTick::Tick), decltype(&SWidget::Tick)>);

	// Widgets with a Tick override.

	class SLeafWithTick : public SLeafWithoutTick
	{
	public:
		SLATE_BEGIN_ARGS(SLeafWithTick) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}

		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
		{
		}
	};

	class SLeafWithInheritedTick : public SLeafWithTick
	{
	public:
		SLATE_BEGIN_ARGS(SLeafWithInheritedTick) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}
	};

	class SLeafWithProtectedTick : public SLeafWithoutTick
	{
	public:
		SLATE_BEGIN_ARGS(SLeafWithProtectedTick) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}

	protected:
		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
		{
		}
	};

	class SLeafWithPrivateTick : public SLeafWithoutTick
	{
	public:
		SLATE_BEGIN_ARGS(SLeafWithPrivateTick) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}

	private:
		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
		{
		}
	};

	class SLeafWithInheritedProtectedTick : public SLeafWithProtectedTick
	{
	public:
		SLATE_BEGIN_ARGS(SLeafWithInheritedProtectedTick) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}
	};

	class SLeafWithInheritedPrivateTick : public SLeafWithPrivateTick
	{
	public:
		SLATE_BEGIN_ARGS(SLeafWithInheritedPrivateTick) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}
	};

	// Widgets that hide Tick without an override.

	// SLeafWithOtherTick hides SWidget::Tick on purpose, so the warning for a hidden virtual function is disabled.
#if PLATFORM_COMPILER_CLANG
	#pragma clang diagnostic push
	#pragma clang diagnostic ignored "-Woverloaded-virtual"
#elif PLATFORM_MICROSOFT
	#pragma warning(push)
	#pragma warning(disable:4263)
	#pragma warning(disable:4264)
#endif

	class SLeafWithOtherTick : public SLeafWithoutTick
	{
	public:
		SLATE_BEGIN_ARGS(SLeafWithOtherTick) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}

		void Tick(float InDeltaTime)
		{
		}
	};

#if PLATFORM_COMPILER_CLANG
	#pragma clang diagnostic pop
#elif PLATFORM_MICROSOFT
	#pragma warning(pop)
#endif

	// Widgets with more than one Tick.

	class SLeafWithTickAndOverload : public SLeafWithoutTick
	{
	public:
		SLATE_BEGIN_ARGS(SLeafWithTickAndOverload) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}

		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
		{
		}

		void Tick(float InDeltaTime)
		{
		}
	};

	/** Brings back SWidget::Tick next to another Tick, like STransportControl. */
	class SLeafWithSWidgetTickAndOverload : public SLeafWithoutTick
	{
	public:
		SLATE_BEGIN_ARGS(SLeafWithSWidgetTickAndOverload) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}

		using SWidget::Tick;

		void Tick(float InDeltaTime)
		{
		}
	};

	/** A base class outside Slate with its own Tick, like FTickableEditorObject. */
	class FTickableBase
	{
	public:
		virtual ~FTickableBase() = default;

		virtual void Tick(float InDeltaTime)
		{
		}
	};

	class SLeafWithTwoTickBases : public SLeafWithoutTick, public FTickableBase
	{
	public:
		SLATE_BEGIN_ARGS(SLeafWithTwoTickBases) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}
	};

	// Known limitation of the check.

	class SLeafThatRecordsTick : public SLeafWithoutTick
	{
	public:
		SLATE_BEGIN_ARGS(SLeafThatRecordsTick) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}

		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
		{
			bTicked = true;
		}

		bool bTicked = false;
	};

	/** Brings back SWidget::Tick over the Tick override of its base class. */
	class SLeafWithSWidgetTickOverInheritedTick : public SLeafThatRecordsTick
	{
	public:
		SLATE_BEGIN_ARGS(SLeafWithSWidgetTickOverInheritedTick) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}

		/** Makes the name Tick refer to SWidget::Tick. A call to Tick still runs SLeafThatRecordsTick::Tick, because the call is virtual. */
		using SWidget::Tick;
	};

	// User Widgets.

	/** The public class of a User Widget. Like SWidgetReflector, the public class does not declare Tick. */
	class SUserWidgetWithHiddenTick : public SUserWidget
	{
	public:
		SLATE_USER_ARGS(SUserWidgetWithHiddenTick) {}
		SLATE_END_ARGS()

		virtual void Construct(const FArguments& InArgs) = 0;
	};

	/** The public class of a User Widget. Its hidden class does not declare Tick either. */
	class SUserWidgetWithoutTick : public SUserWidget
	{
	public:
		SLATE_USER_ARGS(SUserWidgetWithoutTick) {}
		SLATE_END_ARGS()

		virtual void Construct(const FArguments& InArgs) = 0;
	};

	// SUserWidgetWithHiddenTick::Tick names SWidget::Tick. The type check in TSlateDecl would therefore disable ticking if it ran on User Widgets.
	static_assert(std::is_same_v<decltype(&SUserWidgetWithHiddenTick::Tick), decltype(&SWidget::Tick)>);

	namespace Implementation
	{
		/** The hidden class returned by SUserWidgetWithHiddenTick::New. */
		class SUserWidgetWithHiddenTick : public WidgetTick::SUserWidgetWithHiddenTick
		{
		public:
			virtual void Construct(const FArguments& InArgs) override
			{
				SUserWidget::Construct(SUserWidget::FArguments());
			}

			virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
			{
			}
		};

		/** The hidden class returned by SUserWidgetWithoutTick::New. */
		class SUserWidgetWithoutTick : public WidgetTick::SUserWidgetWithoutTick
		{
		public:
			virtual void Construct(const FArguments& InArgs) override
			{
				SUserWidget::Construct(SUserWidget::FArguments());
			}
		};
	}

	TSharedRef<SUserWidgetWithHiddenTick> SUserWidgetWithHiddenTick::New()
	{
		return MakeShareable(new Implementation::SUserWidgetWithHiddenTick());
	}

	TSharedRef<SUserWidgetWithoutTick> SUserWidgetWithoutTick::New()
	{
		return MakeShareable(new Implementation::SUserWidgetWithoutTick());
	}

	// Calls to SetCanTick.

	class SLeafThatSetsCanTick : public SLeafWithoutTick
	{
	public:
		SLATE_BEGIN_ARGS(SLeafThatSetsCanTick) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			SetCanTick(true);
		}
	};

	class SLeafWithTickThatClearsCanTick : public SLeafWithTick
	{
	public:
		SLATE_BEGIN_ARGS(SLeafWithTickThatClearsCanTick) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			SetCanTick(false);
		}
	};

	class SLeafThatSetsCanTickInConstructor : public SLeafWithoutTick
	{
	public:
		SLATE_BEGIN_ARGS(SLeafThatSetsCanTickInConstructor) {}
		SLATE_END_ARGS()

		SLeafThatSetsCanTickInConstructor()
		{
			// Has no effect when SNew creates this class, because the class does not override Tick.
			SetCanTick(true);
		}

		void Construct(const FArguments& InArgs)
		{
		}
	};

	class SLeafWithTickThatClearsCanTickInConstructor : public SLeafWithTick
	{
	public:
		SLATE_BEGIN_ARGS(SLeafWithTickThatClearsCanTickInConstructor) {}
		SLATE_END_ARGS()

		SLeafWithTickThatClearsCanTickInConstructor()
		{
			// Stays in effect when SNew creates this class, because the class overrides Tick.
			SetCanTick(false);
		}

		void Construct(const FArguments& InArgs)
		{
		}
	};

	class SLeafWithBaseThatSetsCanTickInConstructor : public SLeafThatSetsCanTickInConstructor
	{
	public:
		SLATE_BEGIN_ARGS(SLeafWithBaseThatSetsCanTickInConstructor) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}
	};

	class SLeafThatClearsCanTickInConstructor : public SLeafWithoutTick
	{
	public:
		SLATE_BEGIN_ARGS(SLeafThatClearsCanTickInConstructor) {}
		SLATE_END_ARGS()

		SLeafThatClearsCanTickInConstructor()
		{
			// Has no effect when SNew creates this class, but stays in effect for a subclass with a Tick override.
			SetCanTick(false);
		}

		void Construct(const FArguments& InArgs)
		{
		}
	};

	class SLeafWithTickAndBaseThatClearsCanTickInConstructor : public SLeafThatClearsCanTickInConstructor
	{
	public:
		SLATE_BEGIN_ARGS(SLeafWithTickAndBaseThatClearsCanTickInConstructor) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
		}

		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
		{
		}
	};
}

BEGIN_DEFINE_SPEC(FSlateWidgetTickTest, "Slate.Core.Widget.Tick", EAutomationTestFlags::EngineFilter | EAutomationTestFlags_ApplicationContextMask)
END_DEFINE_SPEC(FSlateWidgetTickTest)

// Tests which widgets SNew creates with ticking disabled.
void FSlateWidgetTickTest::Define()
{
	using namespace UE::SlateCore::Tests::WidgetTick;

	Describe("SNew", [this]()
	{
		// Widgets without a Tick override.

		It("Disables ticking when a widget does not override tick", [this]()
		{
			TSharedRef<SWidget> LeafWidget = SNew(SLeafWithoutTick);
			TestFalse(TEXT("SNew: a leaf widget without a Tick override must not tick by default"), LeafWidget->GetCanTick());

			TSharedRef<SWidget> CompoundWidget = SNew(SCompoundWithoutTick);
			TestFalse(TEXT("SNew: a compound widget without a Tick override must not tick by default"), CompoundWidget->GetCanTick());
		});

		// Widgets with a Tick override.

		It("Keeps ticking enabled for a widget with a public tick override", [this]()
		{
			TSharedRef<SWidget> Widget = SNew(SLeafWithTick);
			TestTrue(TEXT("SNew: a widget with a Tick override must tick by default"), Widget->GetCanTick());

			TSharedRef<SWidget> InheritedWidget = SNew(SLeafWithInheritedTick);
			TestTrue(TEXT("SNew: a widget must tick by default when it inherits a Tick override"), InheritedWidget->GetCanTick());
		});

		It("Keeps ticking enabled for a widget with a protected tick override", [this]()
		{
			TSharedRef<SWidget> Widget = SNew(SLeafWithProtectedTick);
			TestTrue(TEXT("SNew: a widget with a protected Tick override must tick by default"), Widget->GetCanTick());

			// Like SComboButton, which inherits the protected Tick of SMenuAnchor.
			TSharedRef<SWidget> InheritedWidget = SNew(SLeafWithInheritedProtectedTick);
			TestTrue(TEXT("SNew: a widget must tick by default when it inherits a protected Tick override"), InheritedWidget->GetCanTick());
		});

		It("Keeps ticking enabled for a widget with a private tick override", [this]()
		{
			TSharedRef<SWidget> Widget = SNew(SLeafWithPrivateTick);
			TestTrue(TEXT("SNew: a widget with a private Tick override must tick by default"), Widget->GetCanTick());

			TSharedRef<SWidget> InheritedWidget = SNew(SLeafWithInheritedPrivateTick);
			TestTrue(TEXT("SNew: a widget must tick by default when it inherits a private Tick override"), InheritedWidget->GetCanTick());
		});

		// Widgets that hide Tick without an override.

		It("Keeps ticking enabled when a widget hides tick with other parameters", [this]()
		{
			// SNew finds only this Tick, and its type differs from SWidget::Tick, so SNew keeps ticking enabled.
			// The widget then ticks for nothing, which wastes time but is safe.
			TSharedRef<SWidget> Widget = SNew(SLeafWithOtherTick);
			TestTrue(TEXT("SNew: a widget must tick by default when it hides Tick with other parameters"), Widget->GetCanTick());
		});

		// Widgets with more than one Tick.

		It("Keeps ticking enabled for a widget with a tick override and a tick overload", [this]()
		{
			TSharedRef<SWidget> Widget = SNew(SLeafWithTickAndOverload);
			TestTrue(TEXT("SNew: a widget with a Tick override and a Tick overload must tick by default"), Widget->GetCanTick());
		});

		It("Keeps ticking enabled for a widget that brings back SWidget::Tick next to a tick overload", [this]()
		{
			// &SLeafWithSWidgetTickAndOverload::Tick names two functions, so the type check is false and SNew keeps ticking enabled. The widget then ticks for nothing, which is safe.
			TSharedRef<SWidget> Widget = SNew(SLeafWithSWidgetTickAndOverload);
			TestTrue(TEXT("SNew: a widget with 'using SWidget::Tick' and a Tick overload must tick by default"), Widget->GetCanTick());
		});

		It("Keeps ticking enabled for a widget with two base classes that declare tick", [this]()
		{
			// Tick is ambiguous between the two base classes, so the type check is false and SNew keeps ticking enabled. The widget then ticks for nothing, which is safe.
			TSharedRef<SWidget> Widget = SNew(SLeafWithTwoTickBases);
			TestTrue(TEXT("SNew: a widget with two base classes that declare Tick must tick by default"), Widget->GetCanTick());
		});

		// Known limitation of the check.

		It("[Known limitation] disables ticking when a widget brings back SWidget::Tick over an inherited tick override", [this]()
		{
			// This is a known limitation, and no widget in the code base does this.
			// The using-declaration makes SNew find SWidget::Tick, but the inherited override still runs.
			// SNew therefore disables ticking of a widget that needs it.
			// Reflection in a future C++ version could fix this, because it can list the base classes of the widget.
			// To make this widget tick anyway, call SetCanTick(true) in Construct or after SNew.
			TSharedRef<SLeafWithSWidgetTickOverInheritedTick> Widget = SNew(SLeafWithSWidgetTickOverInheritedTick);
			TestFalse(TEXT("SNew: known limitation, a widget with 'using SWidget::Tick' over an inherited Tick override does not tick by default"), Widget->GetCanTick());

			Widget->Tick(FGeometry(), 0.0, 0.0f);
			TestTrue(TEXT("SNew: the inherited Tick override of the widget must still run when Tick is called"), Widget->bTicked);
		});

		// User Widgets.

		It("Keeps ticking enabled for a User Widget that overrides tick", [this]()
		{
			TSharedRef<SWidget> Widget = SNew(SUserWidgetWithHiddenTick);
			TestTrue(TEXT("SNew: a User Widget must tick when its hidden class overrides Tick"), Widget->GetCanTick());
		});

		It("Keeps ticking enabled for a User Widget without a tick override", [this]()
		{
			// TSlateDecl skips the type check for every User Widget, because the public class does not show the Tick of the hidden class.
			// A User Widget without a Tick override therefore still ticks.
			TSharedRef<SWidget> Widget = SNew(SUserWidgetWithoutTick);
			TestTrue(TEXT("SNew: a User Widget without a Tick override must still tick"), Widget->GetCanTick());
		});

		// Calls to SetCanTick.

		It("Disables ticking for a widget without a tick override, even though its C++ constructor enables it", [this]()
		{
			// SNew disables ticking after the C++ constructor and before Construct, so the call in the constructor has no effect.
			// The widget loses nothing, because without a Tick override, ticking only calls the empty SWidget::Tick.
			// SNew checks only the class it creates. For a subclass with a Tick override, SNew does not change the value set by the C++ constructors.
			// To make this widget tick anyway, call SetCanTick(true) in Construct or after SNew.
			TSharedRef<SWidget> Widget = SNew(SLeafThatSetsCanTickInConstructor);
			TestFalse(TEXT("SNew: a widget without a Tick override must not tick, even when its C++ constructor calls SetCanTick(true)"), Widget->GetCanTick());
		});

		It("Keeps ticking disabled when a widget with a tick override disables it in its C++ constructor", [this]()
		{
			TSharedRef<SWidget> Widget = SNew(SLeafWithTickThatClearsCanTickInConstructor);
			TestFalse(TEXT("SNew: a widget must not tick when its C++ constructor calls SetCanTick(false)"), Widget->GetCanTick());
		});

		It("Disables ticking for a widget without a tick override, even though the C++ constructor of its base class enables it", [this]()
		{
			// To make this widget tick anyway, call SetCanTick(true) in Construct or after SNew.
			TSharedRef<SWidget> Widget = SNew(SLeafWithBaseThatSetsCanTickInConstructor);
			TestFalse(TEXT("SNew: a widget without a Tick override must not tick, even when the C++ constructor of its base class calls SetCanTick(true)"), Widget->GetCanTick());
		});

		It("Keeps ticking disabled when a widget with a tick override inherits a C++ constructor that disables it", [this]()
		{
			TSharedRef<SWidget> Widget = SNew(SLeafWithTickAndBaseThatClearsCanTickInConstructor);
			TestFalse(TEXT("SNew: a widget with a Tick override must not tick when the C++ constructor of its base class calls SetCanTick(false)"), Widget->GetCanTick());
		});

		It("Lets Construct enable ticking when a widget does not override tick", [this]()
		{
			TSharedRef<SWidget> Widget = SNew(SLeafThatSetsCanTick);
			TestTrue(TEXT("SNew: a widget must tick when its Construct calls SetCanTick(true)"), Widget->GetCanTick());
		});

		It("Lets Construct disable ticking when a widget overrides tick", [this]()
		{
			TSharedRef<SWidget> Widget = SNew(SLeafWithTickThatClearsCanTick);
			TestFalse(TEXT("SNew: a widget must not tick when its Construct calls SetCanTick(false)"), Widget->GetCanTick());
		});

		It("Lets a caller enable ticking after SNew when a widget does not override tick", [this]()
		{
			TSharedRef<SWidget> Widget = SNew(SLeafWithoutTick);
			Widget->SetCanTick(true);
			TestTrue(TEXT("SNew: a widget must tick when SetCanTick(true) is called after SNew"), Widget->GetCanTick());
		});

		// Other ways to create a widget.

		It("Disables ticking with SAssignNew and SArgumentNew when a widget does not override tick", [this]()
		{
			// Same result as SNew. SAssignNew and SArgumentNew use the same code.
			TSharedPtr<SLeafWithoutTick> AssignedWidget;
			SAssignNew(AssignedWidget, SLeafWithoutTick);
			TestFalse(TEXT("SAssignNew: a widget without a Tick override must not tick by default"), AssignedWidget->GetCanTick());

			TSharedRef<SWidget> ArgumentWidget = SArgumentNew(SLeafWithoutTick::FArguments(), SLeafWithoutTick);
			TestFalse(TEXT("SArgumentNew: a widget without a Tick override must not tick by default"), ArgumentWidget->GetCanTick());
		});

		It("Keeps ticking enabled for a widget created without SNew", [this]()
		{
			TSharedRef<SWidget> Widget = MakeShared<SLeafWithoutTick>();
			TestTrue(TEXT("MakeShared: a widget created without SNew must tick by default"), Widget->GetCanTick());
		});
	});

	// The volatile update list holds the widgets updated every frame by an invalidation root.
	Describe("VolatileUpdateList", [this]()
	{
		struct FVolatileContext
		{
			TSharedPtr<SWidget> WidgetWithoutTick;
			TSharedPtr<SWidget> WidgetWithTick;
			TSharedPtr<SVerticalBox> Root;
			TUniquePtr<FSlateInvalidationWidgetList> WidgetList;

			bool IsInVolatileUpdateList(const SWidget& Widget) const
			{
				for (FSlateInvalidationWidgetList::FWidgetVolatileUpdateIterator It = WidgetList->CreateWidgetVolatileUpdateIterator(false); It.IsValid(); It.Advance())
				{
					if ((*WidgetList)[It.GetCurrentIndex()].GetWidget() == &Widget)
					{
						return true;
					}
				}
				return false;
			}
		};

		TSharedRef<FVolatileContext> Context = MakeShared<FVolatileContext>();

		BeforeEach([Context]()
		{
			Context->WidgetWithoutTick = SNew(SLeafWithoutTick);
			Context->WidgetWithTick = SNew(SLeafWithTick);
			Context->Root = SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				[
					Context->WidgetWithoutTick.ToSharedRef()
				]
				+ SVerticalBox::Slot()
				[
					Context->WidgetWithTick.ToSharedRef()
				];

			Context->WidgetList = MakeUnique<FSlateInvalidationWidgetList>(FSlateInvalidationRootHandle(), FSlateInvalidationWidgetList::FArguments());
			Context->WidgetList->BuildWidgetList(Context->Root.ToSharedRef());
		});

		AfterEach([Context]()
		{
			Context->WidgetList.Reset();
			Context->Root.Reset();
			Context->WidgetWithTick.Reset();
			Context->WidgetWithoutTick.Reset();
		});

		It("Skips a widget without a tick override", [this, Context]()
		{
			TestFalse(TEXT("VolatileUpdateList: a widget without a Tick override must not be in the list"), Context->IsInVolatileUpdateList(*Context->WidgetWithoutTick));
		});

		It("Adds a widget that overrides tick", [this, Context]()
		{
			TestTrue(TEXT("VolatileUpdateList: a widget with a Tick override must be in the list"), Context->IsInVolatileUpdateList(*Context->WidgetWithTick));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
