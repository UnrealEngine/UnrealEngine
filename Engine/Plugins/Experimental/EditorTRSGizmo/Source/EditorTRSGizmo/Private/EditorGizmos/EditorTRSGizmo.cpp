// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorGizmos/EditorTRSGizmo.h"

#include "AnimationCoreLibrary.h"
#include "BaseBehaviors/ClickDragBehavior.h"
#include "BaseBehaviors/MouseHoverBehavior.h"
#include "BaseGizmos/AxisSources.h"
#include "BaseGizmos/GizmoElementGroup.h"
#include "BaseGizmos/GizmoElementShapes.h"
#include "BaseGizmos/GizmoMath.h"
#include "BaseGizmos/GizmoRenderingUtil.h"
#include "BaseGizmos/GizmoUtil.h"
#include "BaseGizmos/StateTargets.h"
#include "Behaviors/SingleClickAndDragBehavior.h"
#include "Behaviors/ViewportClickDragBehavior.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "ContextObjectStore.h"
#include "Debug/GizmoElementDebugProvider.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "EditorGizmoElementSharedPrivate.h"
#include "EditorGizmos/EditorGizmoMath.h"
#include "EditorGizmos/EditorTransformProxy.h"
#include "EditorGizmos/GizmoElementGimbal.h"
#include "EditorGizmos/GizmoElementRotateAxis.h"
#include "EditorGizmos/GizmoElementTranslate.h"
#include "EditorGizmos/TransformGizmo.h"
#include "EditorInteractiveToolsFrameworkStyle.h"
#include "EditorToolDataVisualizer.h"
#include "EditorTRSSettings.h"
#include "Framework/Application/SlateApplication.h"
#include "GizmoElementRotateAxisSet.h"
#include "GizmoElementScaleAxis.h"
#include "GizmoElementScaleGroup.h"
#include "GizmoElementTranslateGroup.h"
#include "GlobalRenderResources.h"
#include "Intersection/IntersectionUtil.h"
#include "Materials/Material.h"
#include "Math/UnitConversion.h"
#include "Misc/AxisDisplayInfo.h"
#include "SceneQueries/SceneSnappingManager.h"
#include "Selection.h"
#include "SGizmoCursor.h"
#include "ToolDataVisualizer.h"
#include "Tools/AssetEditorContextInterface.h"
#include "ViewportInteractions/ViewportInteraction.h"

#define LOCTEXT_NAMESPACE "UEditorTRSGizmo"

DEFINE_LOG_CATEGORY_STATIC(LogTransformGizmo, Log, All);

ENUM_RANGE_BY_COUNT(ETransformGizmoPartIdentifier, ETransformGizmoPartIdentifier::Max);

namespace GizmoLocals
{

// NOTE these variables are not intended to remain here indefinitely.
// Their purpose is to experiment the new behavior of rotation gizmos.

static bool DoDebugDraw()
{
	constexpr const TCHAR* CVarName = TEXT("Gizmos.DebugDraw");
	if (IConsoleVariable* DebugDrawCVar = IConsoleManager::Get().FindConsoleVariable(CVarName, false))
	{
		return DebugDrawCVar->GetBool();
	}

	return false;
}

}

extern ENGINE_API float GAverageFPS;

namespace UE::Editor::InteractiveToolsFramework
{
	namespace Private
	{
		namespace TransformGizmoLocals
		{
			constexpr bool bAllowMultiElementParts = true;
			constexpr bool bUseScreenspaceScaling = true;

			constexpr bool bLogStateChanges = false;
			constexpr bool bLogTranslation = false;
			constexpr bool bLogRotation = false;
			constexpr bool bLogScale = false;
			
			constexpr bool bEnableProfiling = true;

			constexpr FLazyName RenderName = TEXT("Render");
			constexpr FLazyName DrawHUDName = TEXT("DrawHUD");
			constexpr FLazyName DrawDebugName = TEXT("DrawDebug");
			constexpr FLazyName PendingFunctionExecutionName = TEXT("PendingFunctionExecution");
			constexpr FLazyName GetActiveTransformName = TEXT("GetActiveTransform");
			constexpr FLazyName DragTranslateAxisName = TEXT("DragTranslateAxis");
			constexpr FLazyName DragTranslatePlanarName = TEXT("DragTranslatePlanar");
			constexpr FLazyName DragTranslateUniformName = TEXT("DragScreenSpaceTranslate");
			constexpr FLazyName DragRotateAxisName = TEXT("DragRotateAxis");
			constexpr FLazyName DragGimbalRotateAxisName = TEXT("DragGimbalRotateAxis");
			constexpr FLazyName DragRotateScreenName = TEXT("DragRotateScreen");
			constexpr FLazyName DragRotateArcBallName = TEXT("DragRotateArcBall");
			constexpr FLazyName DragScaleAxisName = TEXT("DragScaleAxis");
			constexpr FLazyName DragScalePlanarName = TEXT("DragScalePlanar");
			constexpr FLazyName DragScaleUniformName = TEXT("DragScaleUniform");

			// Returns true if all axis have a uniform sign, and outputs that common sign to OutUniformSign.
			// @see: FComponentElementLevelEditorViewportInteractionCustomization::ValidateScale
			bool GetEffectiveSignForAxisList(const EAxisList::Type InAxisList, const FVector& InVector, int8& OutUniformSign)
			{
				bool bEnabledAxes[3];
				GizmoMath::GetBoolsFromAxisList(InAxisList, bEnabledAxes);

				int32 NumEnabledAxis = 0;
				bool bFirstSignIsPositive = true;
				bool bHasUniformSign = true;

				for (int32 AxisIndex = 0; AxisIndex < 3; ++AxisIndex)
				{
					if (bEnabledAxes[AxisIndex])
					{
						bool bIsZero = FMath::IsNearlyZero(InVector[AxisIndex]);
						bool bIsPositive = bIsZero ? true : InVector[AxisIndex] > 0.0f;
						if (NumEnabledAxis == 0) // Check first
						{
							bFirstSignIsPositive = bIsPositive;
						}
						else
						{
							if (bFirstSignIsPositive != bIsPositive)
							{
								bHasUniformSign = false;
							}
						}

						OutUniformSign = bIsPositive ? 1 : -1;

						NumEnabledAxis++;
					}
				}

				return bHasUniformSign;
			}

			const FString& GetInteractionStateName(const EGizmoElementInteractionState InState)
			{
				static TArray<FString> ValueNames = {
					TEXT("None"),
					TEXT("Hovering"),
					TEXT("Interacting"),
					TEXT("Selected"),
					TEXT("Subdued")
				};

				return ValueNames[static_cast<int32>(InState)];
			}

			FName GetTransformPartName(const ETransformGizmoPartIdentifier InPart)
			{
				static TArray<FName> ValueNames;

				// Init
				if (ValueNames.IsEmpty())
				{
					ValueNames.Reserve(static_cast<int32>(ETransformGizmoPartIdentifier::Max));

					UEnum* Enum = StaticEnum<ETransformGizmoPartIdentifier>();
					if (Enum)
					{
						// First element is "Default", which shouldn't show with any text
						ValueNames.Emplace(NAME_None);
						for (int32 ValueIdx = 1; ValueIdx < static_cast<int32>(ETransformGizmoPartIdentifier::Max); ++ValueIdx)
						{
							ValueNames.Emplace(FName(Enum->GetDisplayNameTextByIndex(ValueIdx).ToString()));
						}
					}
				}

				return ValueNames[static_cast<int32>(InPart)];
			}

			// Wraps AxisDisplayInfo::GetAxisColor to adjust according to Style settings
			FLinearColor GetAxisColor(const EAxisList::Type InAxis, const FTransformGizmoStyle& InStyle)
			{
				EAxisList::Type SingleAxis = InAxis;;

				// If this axis is a combination for Planar, reduce to a single axis
				if (InAxis == EAxisList::YZ)
				{
					SingleAxis = EAxisList::X;
				}
				else if (InAxis == EAxisList::XZ)
				{
					SingleAxis = EAxisList::Y;
				}
				else if (InAxis == EAxisList::XY)
				{
					SingleAxis = EAxisList::Z;
				}
				
				FLinearColor Result = AxisDisplayInfo::GetAxisColor(SingleAxis);
				if (InStyle.bUseAxisColorOverrideX
					&& (SingleAxis == EAxisList::X || SingleAxis == EAxisList::Forward))
				{
					return InStyle.AxisColorOverrideX;
				}
				else if (InStyle.bUseAxisColorOverrideY
					&& (SingleAxis == EAxisList::Y || SingleAxis == EAxisList::Left))
				{
					return InStyle.AxisColorOverrideY;
				}
				else if (InStyle.bUseAxisColorOverrideZ
					&& (SingleAxis == EAxisList::Z || SingleAxis == EAxisList::Up))
				{
					return InStyle.AxisColorOverrideZ;
				}

				return Result;
			}

			// @todo: move to GizmoViewContext
			FVector DeprojectScreenToWorld(const FVector2D& InScreenPoint, const UGizmoViewContext* InGizmoViewContext)
			{
				if (!InGizmoViewContext)
				{
					return FVector::ZeroVector;
				}

				FVector WorldPos;
				FVector WorldDirection; // Unused
				FSceneView::DeprojectScreenToWorld(
					InScreenPoint,
					InGizmoViewContext->GetUnscaledViewRect(),
					InGizmoViewContext->ViewMatrices.GetInvViewProjectionMatrix(), WorldPos, WorldDirection);

				return WorldPos;
			}

			void LogStateChanged(const FName InStateName, const bool bInStateToggle)
			{
				if constexpr (bLogStateChanges)
				{
					UE_LOG(LogTransformGizmo, Verbose, TEXT("[%lli] %s: %s"),
						GFrameCounter,
						*InStateName.ToString(),
						bInStateToggle ? TEXT("On") : TEXT("Off"));	
				}
			}

			/** Applies values to the given Style, if those corresponding values are Defaults. */
			template <typename ToType
				UE_REQUIRES(std::is_base_of_v<FGizmoStyleBase, ToType>)>
			static void ApplyTransformStyleTo(const FTransformGizmoStyle& InFrom, ToType& InTo)
			{
				InTo.MinLineThickness = InTo.MinLineThickness == InTo.DefaultMinLineThickness ? InFrom.MinLineThickness : InTo.MinLineThickness;
				InTo.LineThicknessMultiplier = InTo.LineThicknessMultiplier == InTo.DefaultLineThicknessMultiplier ? InFrom.LineThicknessMultiplier : InTo.LineThicknessMultiplier;
				InTo.HoverLineThicknessMultiplier = InTo.HoverLineThicknessMultiplier == InTo.DefaultHoverLineThicknessMultiplier ? InFrom.HoverLineThicknessMultiplier : InTo.HoverLineThicknessMultiplier;
			}
		}

		struct FTransformGizmoAccessorPrivate
		{
#pragma region Translate
			static FGizmoElementTranslateAxisStyleOverride MakeTranslateAxisStyleOverride(UEditorTRSGizmo& InGizmo, const EAxis::Type InAxis)
			{
				FGizmoElementTranslateAxisStyleOverride StyleOverride;
				StyleOverride.Colors = InGizmo.GetAxisColors(InAxis);
				StyleOverride.Materials = InGizmo.GetAxisMaterials(InAxis);
				StyleOverride.DeltaMaterial = InGizmo.GetAxisMaterialTranslucent(InAxis);
				StyleOverride.VertexColorMaterial = InGizmo.TransparentVertexColorMaterial;

				return StyleOverride;
			}

			static UGizmoElementTranslateGroup::FAxisParameters MakeTranslateAxisParameters(UEditorTRSGizmo& InGizmo, const ETransformGizmoPartIdentifier InPartId, const EAxis::Type InAxis)
			{
				return UGizmoElementTranslateGroup::FAxisParameters{
					static_cast<uint32>(InPartId),
					EAxisList::FromAxis(InAxis),
					MakeTranslateAxisStyleOverride(InGizmo, InAxis)
				};
			}
	
			static FGizmoElementTranslateAxisStyle MakeTranslateAxisStyle(const FTransformGizmoStyle& InParentStyle, UMaterialInterface* InVertexColorMaterial, const float InSizeCoefficient)
			{
				FGizmoElementTranslateAxisStyle ElementStyle = InParentStyle.TranslateStyle.AxisStyle;
				TransformGizmoLocals::ApplyTransformStyleTo(InParentStyle, ElementStyle);
				ElementStyle.SizeCoefficient = InSizeCoefficient;
				ElementStyle.AxisLengthMultiplier = InParentStyle.AxisSizeMultiplier;
				ElementStyle.VertexColorMaterial = InVertexColorMaterial;
				ElementStyle.DeltaTextBackgroundColor = InParentStyle.DeltaTextBackgroundColor;

				return ElementStyle;
			}

			static FGizmoElementTranslateAxisStyle MakeTranslateAxisStyle(const FTransformGizmoStyle& InParentStyle, const FGizmoPerStateValueMaterialVariant& InMaterials, const FGizmoPerStateValueLinearColor& InColors, UMaterialInterface* InVertexColorMaterial, const float InSizeCoefficient)
			{
				FGizmoElementTranslateAxisStyle ElementStyle = MakeTranslateAxisStyle(InParentStyle, InVertexColorMaterial, InSizeCoefficient);
				ElementStyle.Materials = InMaterials;
				ElementStyle.Colors = InColors;

				return ElementStyle;
			}

			static FGizmoElementTranslateStyle MakeTranslateStyle(const FTransformGizmoStyle& InParentStyle, UMaterialInterface* InVertexColorMaterial, const float InSizeCoefficient)
			{
				FGizmoElementTranslateStyle ElementStyle = InParentStyle.TranslateStyle;
				TransformGizmoLocals::ApplyTransformStyleTo(InParentStyle, ElementStyle);
				ElementStyle.SizeCoefficient = InSizeCoefficient;
				ElementStyle.AxisStyle = MakeTranslateAxisStyle(InParentStyle, InVertexColorMaterial, InSizeCoefficient);

				return ElementStyle;
			}

			static FGizmoElementTranslateStyle MakeTranslateStyle(const FTransformGizmoStyle& InParentStyle, const FGizmoPerStateValueMaterialVariant& InMaterials, const FGizmoPerStateValueLinearColor& InColors, UMaterialInterface* InVertexColorMaterial, const float InSizeCoefficient)
			{
				FGizmoElementTranslateStyle ElementStyle = MakeTranslateStyle(InParentStyle, InVertexColorMaterial, InSizeCoefficient);
				ElementStyle.AxisStyle = MakeTranslateAxisStyle(InParentStyle, InMaterials, InColors, InVertexColorMaterial, InSizeCoefficient);

				return ElementStyle;
			}
#pragma endregion Translate

#pragma region Rotate
			static FGizmoElementRotateAxisStyleOverride MakeRotateAxisStyleOverride(UEditorTRSGizmo& InGizmo, const EAxis::Type InAxis)
			{
				FGizmoElementRotateAxisStyleOverride StyleOverride;
				StyleOverride.Colors = InGizmo.GetAxisColors(InAxis);
				StyleOverride.Materials = InGizmo.GetAxisMaterials(InAxis);
				StyleOverride.DeltaMaterial = InGizmo.GetAxisMaterialTranslucent(InAxis);
				StyleOverride.VertexColorMaterial = InGizmo.TransparentVertexColorMaterial;

				return StyleOverride;
			}

			static UGizmoElementRotateAxisSet::FAxisParameters MakeRotateAxisParameters(UEditorTRSGizmo& InGizmo, const ETransformGizmoPartIdentifier InPartId, const EAxis::Type InAxis)
			{
				return UGizmoElementRotateAxisSet::FAxisParameters{
					static_cast<uint32>(InPartId),
					EAxisList::FromAxis(InAxis),
					MakeRotateAxisStyleOverride(InGizmo, InAxis)
				};
			}

			static FGizmoElementRotateAxisStyle MakeRotateAxisStyle(const FTransformGizmoStyle& InParentStyle, UMaterialInterface* InVertexColorMaterial, const float InSizeCoefficient)
			{
				FGizmoElementRotateAxisStyle ElementStyle = InParentStyle.RotateStyle.AxisStyle;
				TransformGizmoLocals::ApplyTransformStyleTo(InParentStyle, ElementStyle);
				ElementStyle.SizeCoefficient = InSizeCoefficient;
				ElementStyle.RadiusMultiplier = InParentStyle.AxisSizeMultiplier;
				ElementStyle.CursorColor = FLinearColor::Black;
				ElementStyle.VertexColorMaterial = InVertexColorMaterial;
				ElementStyle.DeltaTextBackgroundColor = InParentStyle.DeltaTextBackgroundColor;

				return ElementStyle;
			}

			static FGizmoElementRotateAxisStyle MakeRotateAxisStyle(const FTransformGizmoStyle& InParentStyle, const FGizmoPerStateValueMaterialVariant& InMaterials, const FGizmoPerStateValueLinearColor& InColors, UMaterialInterface* InDeltaMaterial, UMaterialInterface* InVertexColorMaterial, const float InSizeCoefficient)
			{
				FGizmoElementRotateAxisStyle ElementStyle = MakeRotateAxisStyle(InParentStyle, InVertexColorMaterial, InSizeCoefficient);
				ElementStyle.Materials = InMaterials;
				ElementStyle.Colors = InColors;
				ElementStyle.DeltaMaterial = InDeltaMaterial;

				return ElementStyle;
			}
#pragma endregion Rotate

#pragma region Scale
			static FGizmoElementScaleAxisStyleOverride MakeScaleAxisStyleOverride(UEditorTRSGizmo& InGizmo, const EAxis::Type InAxis)
			{
				FGizmoElementScaleAxisStyleOverride StyleOverride;
				StyleOverride.Colors = InGizmo.GetAxisColors(InAxis);
				StyleOverride.Materials = InGizmo.GetAxisMaterials(InAxis);
				StyleOverride.VertexColorMaterial = InGizmo.TransparentVertexColorMaterial;

				return StyleOverride;
			}

			static UGizmoElementScaleGroup::FAxisParameters MakeScaleAxisParameters(UEditorTRSGizmo& InGizmo, const ETransformGizmoPartIdentifier InPartId, const EAxis::Type InAxis)
			{
				return UGizmoElementScaleGroup::FAxisParameters{
					static_cast<uint32>(InPartId),
					EAxisList::FromAxis(InAxis),
					MakeScaleAxisStyleOverride(InGizmo, InAxis)
				};
			}
	
			static FGizmoElementScaleAxisStyle MakeScaleAxisStyle(const FTransformGizmoStyle& InParentStyle, UMaterialInterface* InVertexColorMaterial, const float InSizeCoefficient)
			{
				FGizmoElementScaleAxisStyle ElementStyle = InParentStyle.ScaleStyle.AxisStyle;
				TransformGizmoLocals::ApplyTransformStyleTo(InParentStyle, ElementStyle);
				ElementStyle.SizeCoefficient = InSizeCoefficient;
				ElementStyle.AxisLengthMultiplier = InParentStyle.AxisSizeMultiplier;
				ElementStyle.VertexColorMaterial = InVertexColorMaterial;
				ElementStyle.DeltaTextBackgroundColor = InParentStyle.DeltaTextBackgroundColor;

				return ElementStyle;
			}

			static FGizmoElementScaleAxisStyle MakeScaleAxisStyle(const FTransformGizmoStyle& InParentStyle, const FGizmoPerStateValueMaterialVariant& InMaterials, const FGizmoPerStateValueLinearColor& InColors, UMaterialInterface* InVertexColorMaterial, const float InSizeCoefficient)
			{
				FGizmoElementScaleAxisStyle ElementStyle = MakeScaleAxisStyle(InParentStyle, InVertexColorMaterial, InSizeCoefficient);
				ElementStyle.Materials = InMaterials;
				ElementStyle.Colors = InColors;

				return ElementStyle;
			}

			static FGizmoElementScalePlanarStyleOverride MakeScalePlanarStyleOverride(UEditorTRSGizmo& InGizmo, const EAxisList::Type InAxis, const EAxis::Type InNormalAxis)
			{
				FGizmoElementScalePlanarStyleOverride StyleOverride;
				StyleOverride.Colors = InGizmo.GetAxisColors(InAxis);
				StyleOverride.Materials = InGizmo.GetAxisMaterials(InNormalAxis);
				StyleOverride.VertexColorMaterial = InGizmo.TransparentVertexColorMaterial;

				return StyleOverride;
			}

			static UGizmoElementScaleGroup::FPlanarParameters MakeScalePlanarParameters(UEditorTRSGizmo& InGizmo, const ETransformGizmoPartIdentifier InPartId, const EAxisList::Type InAxis, const EAxis::Type InNormalAxis)
			{
				return UGizmoElementScaleGroup::FPlanarParameters{
					static_cast<uint32>(InPartId),
					InAxis,
					MakeScalePlanarStyleOverride(InGizmo, InAxis, InNormalAxis)
				};
			}
	
			static FGizmoElementScalePlanarStyle MakeScalePlanarStyle(const FTransformGizmoStyle& InParentStyle, UMaterialInterface* InVertexColorMaterial, const float InSizeCoefficient)
			{
				FGizmoElementScalePlanarStyle ElementStyle = InParentStyle.ScaleStyle.PlanarStyle;
				TransformGizmoLocals::ApplyTransformStyleTo(InParentStyle, ElementStyle);
				ElementStyle.SizeCoefficient = InSizeCoefficient;
				ElementStyle.VertexColorMaterial = InVertexColorMaterial;

				return ElementStyle;
			}

			static FGizmoElementScalePlanarStyle MakeScalePlanarStyle(const FTransformGizmoStyle& InParentStyle, const FGizmoPerStateValueMaterialVariant& InMaterials, const FGizmoPerStateValueLinearColor& InColors, UMaterialInterface* InVertexColorMaterial, const float InSizeCoefficient)
			{
				FGizmoElementScalePlanarStyle ElementStyle = MakeScalePlanarStyle(InParentStyle, InVertexColorMaterial, InSizeCoefficient);
				ElementStyle.Materials = InMaterials;
				ElementStyle.Colors = InColors;

				return ElementStyle;
			}

			static FGizmoElementScaleStyle MakeScaleStyle(const UEditorTRSGizmo& InGizmo, const FTransformGizmoStyle& InParentStyle, UMaterialInterface* InVertexColorMaterial, const float InSizeCoefficient)
			{
				FGizmoElementScaleStyle ElementStyle = InParentStyle.ScaleStyle;
				TransformGizmoLocals::ApplyTransformStyleTo(InParentStyle, ElementStyle);
				ElementStyle.SizeCoefficient = InSizeCoefficient;
				ElementStyle.AxisStyle = MakeScaleAxisStyle(InParentStyle, InVertexColorMaterial, InSizeCoefficient);
				ElementStyle.PlanarStyle = MakeScalePlanarStyle(InParentStyle, InVertexColorMaterial, InSizeCoefficient);
				ElementStyle.UniformStyle.Materials.Default = FGizmoMaterialVariant{ InGizmo.GreyMaterial, { } };

				return ElementStyle;
			}

			static FGizmoElementScaleStyle MakeScaleStyle(const UEditorTRSGizmo& InGizmo, const FTransformGizmoStyle& InParentStyle, const FGizmoPerStateValueMaterialVariant& InMaterials, const FGizmoPerStateValueLinearColor& InColors,  UMaterialInterface* InVertexColorMaterial, const float InSizeCoefficient)
			{
				FGizmoElementScaleStyle ElementStyle = MakeScaleStyle(InGizmo, InParentStyle, InVertexColorMaterial, InSizeCoefficient);
				ElementStyle.AxisStyle = MakeScaleAxisStyle(InParentStyle, InMaterials, InColors, InVertexColorMaterial, InSizeCoefficient);
				ElementStyle.PlanarStyle = MakeScalePlanarStyle(InParentStyle, InMaterials, InColors, InVertexColorMaterial, InSizeCoefficient);

				return ElementStyle;
			}
#pragma endregion Scale
		};
	}

	ETransformGizmoPartIdentifier FTransformGizmoAccessor::GetLastHitPart(const UTransformGizmo& InGizmo) const
	{
		return ETransformGizmoPartIdentifier::Default;
		// @todo:
		//return InGizmo.LastHitPart;
	}

	bool FTransformGizmoAccessor::IsPartSelected(const UTransformGizmo& InGizmo, const ETransformGizmoPartIdentifier InPartId) const
	{
		// @todo: selection state moved to HitTarget, update
		return false;
	}

	/** Contains one or more named execution timers. */
	class FTransformGizmoProfiler : public TSharedFromThis<FTransformGizmoProfiler>
	{
	private:
		struct FTimer
		{
			explicit FTimer(const FName InName)
				: Name(InName)
			{
				
			}

			void Begin()
			{
				ExecutionTimeStart = FPlatformTime::Cycles64();

				FrameCountStart = GFrameCounter;
				FrameRateStart = GAverageFPS;

				bIsTiming = true;
			}

			void End()
			{
				const double ExecutionTime = FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - ExecutionTimeStart);

				TotalExecutionTime += ExecutionTime;
				ExecutionCount++;

				AverageExecutionTime = TotalExecutionTime / ExecutionCount;

				FrameCountDelta = GFrameCounter - FrameCountStart;
				FrameRateDelta = GAverageFPS - FrameRateStart;
	
				bIsTiming = false;
			}

			/** Resets the timer, clearing current accumulators etc. */
			void Reset()
			{
				bIsTiming = false;

				TotalExecutionTime = 0;
				ExecutionCount = 0;
				AverageExecutionTime = 0.0;
			}

			FName GetName() const
			{
				return Name;
			}

			FString GetAverageExecutionTimeStr() const
			{
				FNumericUnit<double> DisplayUnit = FUnitConversion::QuantizeUnitsToBestFit<double>(GetAverageExecutionTime(), EUnit::Milliseconds);

				return FString::Format(TEXT("{0}{1}"), FStringFormatOrderedArguments({
					FString::Printf(TEXT("%.2f"), DisplayUnit.Value),
					FUnitConversion::GetUnitDisplayString(DisplayUnit.Units)
					}));
			}

			double GetAverageExecutionTime() const
			{
				return AverageExecutionTime;
			}

			std::atomic_bool bIsTiming = false;

			FName Name;
			float FrameRateStart = 0.0f;
			uint64 FrameCountStart = 0;
			uint64 ExecutionTimeStart = 0;
			double AverageExecutionTime = 0.0;
			double TotalExecutionTime = 0.0;
			uint64 ExecutionCount = 0;
			int64 FrameCountDelta = 0;
			int64 FrameRateDelta = 0;
		};

	public:
		/** Convenience object to begin profiling on creation, and end on destruction. */
		struct FScopedTimer
		{
			explicit FScopedTimer(const TSharedPtr<FTimer>& InTimer)
				: Timer(InTimer)
			{
				if (Private::TransformGizmoLocals::bEnableProfiling && Timer.IsValid())
				{
					Timer->Begin();
				}
			}

			~FScopedTimer()
			{
				if (Private::TransformGizmoLocals::bEnableProfiling && Timer.IsValid())
				{
					Timer->End();
				}
			}

		private:
			TSharedPtr<FTimer> Timer;
		};

	public:
		FScopedTimer BeginScoped(const FName InTimerName)
		{
			if (!Private::TransformGizmoLocals::bEnableProfiling)
			{
				return FScopedTimer(nullptr);
			}

			return FScopedTimer(FindOrAddTimer(InTimerName));
		}

		void Begin(const FName InTimerName)
		{
			if (!Private::TransformGizmoLocals::bEnableProfiling)
			{
				return;
			}

			const TSharedPtr<FTimer> Timer = FindOrAddTimer(InTimerName);
			Timer->Begin();
		}

		void End(const FName InTimerName)
		{
			if (!Private::TransformGizmoLocals::bEnableProfiling)
			{
				return;
			}

			if (const TSharedPtr<FTimer>* FoundTimer = Timers.Find(InTimerName))
			{
				if ((*FoundTimer)->bIsTiming)
				{
					(*FoundTimer)->End();
				}
				else
				{
					ensureAlwaysMsgf(false, TEXT("FGizmoProfiler::End: Timer with name '%s' was not started. Call Begin before you call End."), *InTimerName.ToString());
				}
			}
			else
			{
				ensureAlwaysMsgf(false, TEXT("FGizmoProfiler::End: No timer found with name '%s'"), *InTimerName.ToString());
			}
		}

		/** Resets and restarts the given timer, clearing current accumulators etc. */
		void Reset(const FName InTimerName)
		{
			if (!Private::TransformGizmoLocals::bEnableProfiling)
			{
				return;
			}

			if (const TSharedPtr<FTimer>* FoundTimer = Timers.Find(InTimerName))
			{
				(*FoundTimer)->Reset();
				(*FoundTimer)->Begin();
			}
		}

		FString GetAverageExecutionTimeStr(const FName InTimerName) const
		{
			if (!Private::TransformGizmoLocals::bEnableProfiling)
			{
				return FString();
			}

			if (const TSharedPtr<FTimer>* FoundTimer = Timers.Find(InTimerName))
			{
				return (*FoundTimer)->GetAverageExecutionTimeStr();
			}

			return FString();
		}

		double GetAverageExecutionTime(const FName InTimerName) const
		{
			if (!Private::TransformGizmoLocals::bEnableProfiling)
			{
				return 0.0;
			}

			if (const TSharedPtr<FTimer>* FoundTimer = Timers.Find(InTimerName))
			{
				return (*FoundTimer)->GetAverageExecutionTime();
			}

			return 0.0;
		}

	private:
		TSharedPtr<FTimer> FindOrAddTimer(const FName InTimerName)
		{
			if (const TSharedPtr<FTimer>* FoundTimer = Timers.Find(InTimerName))
			{
				return *FoundTimer;
			}

			return Timers.Emplace(InTimerName, MakeShared<FTimer>(InTimerName));
		}

	private:
		TMap<FName, TSharedPtr<FTimer>> Timers;
	};
}

FTransformGizmoStyle::FTransformGizmoStyle()
{
	AxisColorOverrideX = AxisDisplayInfo::GetAxisColor(EAxisList::X);
	AxisColorOverrideY = AxisDisplayInfo::GetAxisColor(EAxisList::Y);
	AxisColorOverrideZ = AxisDisplayInfo::GetAxisColor(EAxisList::Z);
}

void FTransformGizmoStyle::MakeValid()
{
	constexpr float AxisSizeMultiplierMin = 0.1f;
	AxisSizeMultiplier = FMath::Max(AxisSizeMultiplierMin, AxisSizeMultiplier);
}

#pragma region FGizmoElementInteraction
TMap<ETransformGizmoPartIdentifier, UEditorTRSGizmo::FGizmoElementInteraction::FPartSet> UEditorTRSGizmo::FGizmoElementInteraction::HoverParts =
{
	{
		ETransformGizmoPartIdentifier::TranslateXAxis,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateAll})
		},
	{
		ETransformGizmoPartIdentifier::TranslateYAxis,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateAll})
	},
	{
		ETransformGizmoPartIdentifier::TranslateZAxis,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateAll})
		},{
		ETransformGizmoPartIdentifier::TranslateXYPlanar,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateAll})
	},
	{
		ETransformGizmoPartIdentifier::TranslateXYPlanar,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateAll})
	},
	{
		ETransformGizmoPartIdentifier::TranslateYZPlanar,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateAll})
	},
	{
		ETransformGizmoPartIdentifier::TranslateXZPlanar,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateAll})
	}
};

TMap<ETransformGizmoPartIdentifier, UEditorTRSGizmo::FGizmoElementInteraction::FPartSet> UEditorTRSGizmo::FGizmoElementInteraction::ClickDragParts =
{
	{
		ETransformGizmoPartIdentifier::TranslateXAxis,
		FPartSet(
			{
				ETransformGizmoPartIdentifier::TranslateAll
			})
	},
	{
		ETransformGizmoPartIdentifier::TranslateYAxis,
		FPartSet(
			{
				ETransformGizmoPartIdentifier::TranslateAll
			})
	},
	{
		ETransformGizmoPartIdentifier::TranslateZAxis,
		FPartSet(
			{
				ETransformGizmoPartIdentifier::TranslateAll
			})
	},
	{
		ETransformGizmoPartIdentifier::TranslateXYPlanar,
		FPartSet(
			{
				ETransformGizmoPartIdentifier::TranslateAll
			})
	},
	{
		ETransformGizmoPartIdentifier::TranslateXYPlanar,
		FPartSet(
			{
				ETransformGizmoPartIdentifier::TranslateAll
			})
	},
	{
		ETransformGizmoPartIdentifier::TranslateYZPlanar,
		FPartSet(
			{
				ETransformGizmoPartIdentifier::TranslateAll
			})
	},
	{
		ETransformGizmoPartIdentifier::TranslateXZPlanar,
		FPartSet(
			{
				ETransformGizmoPartIdentifier::TranslateAll
			})
	},
	{
		ETransformGizmoPartIdentifier::TranslateScreenSpace,
		FPartSet(
			{
				ETransformGizmoPartIdentifier::TranslateAll
			})
	}
};

TMap<ETransformGizmoPartIdentifier, UEditorTRSGizmo::FGizmoElementInteraction::FPartSet> UEditorTRSGizmo::FGizmoElementInteraction::SubdueOnInteractParts =
{
	{
		ETransformGizmoPartIdentifier::RotateXAxis,
		FPartSet(FPartSet::FPartRange(
			ETransformGizmoPartIdentifier::RotateXAxis,
			ETransformGizmoPartIdentifier::RotateZGimbal,
			ETransformGizmoPartIdentifier::RotateXAxis))
	},
	{
		ETransformGizmoPartIdentifier::RotateYAxis,
		FPartSet(FPartSet::FPartRange(
			ETransformGizmoPartIdentifier::RotateXAxis,
			ETransformGizmoPartIdentifier::RotateZGimbal,
			ETransformGizmoPartIdentifier::RotateYAxis))
	},
	{
		ETransformGizmoPartIdentifier::RotateZAxis,
		FPartSet(FPartSet::FPartRange( 
			ETransformGizmoPartIdentifier::RotateXAxis,
			ETransformGizmoPartIdentifier::RotateZGimbal,
			ETransformGizmoPartIdentifier::RotateZAxis))
	},
	{
		ETransformGizmoPartIdentifier::RotateXGimbal,
		FPartSet(FPartSet::FPartRange(
			ETransformGizmoPartIdentifier::RotateXAxis,
			ETransformGizmoPartIdentifier::RotateZGimbal,
			ETransformGizmoPartIdentifier::RotateXGimbal))
	},
	{
		ETransformGizmoPartIdentifier::RotateYGimbal,
		FPartSet(FPartSet::FPartRange(
			ETransformGizmoPartIdentifier::RotateXAxis,
			ETransformGizmoPartIdentifier::RotateZGimbal,
			ETransformGizmoPartIdentifier::RotateYGimbal))
	},
	{
		ETransformGizmoPartIdentifier::RotateZGimbal,
		FPartSet(FPartSet::FPartRange(
			ETransformGizmoPartIdentifier::RotateXAxis,
			ETransformGizmoPartIdentifier::RotateZGimbal,
			ETransformGizmoPartIdentifier::RotateZGimbal))
	},
};

TMap<ETransformGizmoPartIdentifier, UEditorTRSGizmo::FGizmoElementInteraction::FPartSet> UEditorTRSGizmo::FGizmoElementInteraction::HideOnInteractParts =
{
	{
		ETransformGizmoPartIdentifier::TranslateXAxis,
		FPartSet(FPartSet::FPartRange(
			ETransformGizmoPartIdentifier::TranslateXAxis,
			ETransformGizmoPartIdentifier::TranslateScreenSpace,
			ETransformGizmoPartIdentifier::TranslateXAxis))
	},
	{
		ETransformGizmoPartIdentifier::TranslateYAxis,
		FPartSet(FPartSet::FPartRange(
			ETransformGizmoPartIdentifier::TranslateXAxis,
			ETransformGizmoPartIdentifier::TranslateScreenSpace,
			ETransformGizmoPartIdentifier::TranslateYAxis))
	},
	{
		ETransformGizmoPartIdentifier::TranslateZAxis,
		FPartSet(FPartSet::FPartRange(
			ETransformGizmoPartIdentifier::TranslateXAxis,
			ETransformGizmoPartIdentifier::TranslateScreenSpace,
			ETransformGizmoPartIdentifier::TranslateZAxis))
	},
	{
		ETransformGizmoPartIdentifier::TranslateXYPlanar,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateZAxis,
			ETransformGizmoPartIdentifier::TranslateScreenSpace,
			ETransformGizmoPartIdentifier::TranslateYZPlanar,
			ETransformGizmoPartIdentifier::TranslateXZPlanar})
	},
	{
		ETransformGizmoPartIdentifier::TranslateYZPlanar,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateXAxis,
			ETransformGizmoPartIdentifier::TranslateScreenSpace,
			ETransformGizmoPartIdentifier::TranslateXYPlanar,
			ETransformGizmoPartIdentifier::TranslateXZPlanar})
	},
	{
		ETransformGizmoPartIdentifier::TranslateXZPlanar,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateYAxis,
			ETransformGizmoPartIdentifier::TranslateScreenSpace,
			ETransformGizmoPartIdentifier::TranslateXYPlanar,
			ETransformGizmoPartIdentifier::TranslateYZPlanar})
	},
	{
		ETransformGizmoPartIdentifier::TranslateScreenSpace,
		FPartSet(FPartSet::FPartRange(
			ETransformGizmoPartIdentifier::TranslateXAxis,
			ETransformGizmoPartIdentifier::TranslateXZPlanar))
	},
	{
		ETransformGizmoPartIdentifier::RotateXAxis,
		FPartSet({
			ETransformGizmoPartIdentifier::RotateScreenSpace
		})
	},
	{
		ETransformGizmoPartIdentifier::RotateYAxis,
		FPartSet({
			ETransformGizmoPartIdentifier::RotateScreenSpace
		})
	},
	{
		ETransformGizmoPartIdentifier::RotateZAxis,
		FPartSet({
			ETransformGizmoPartIdentifier::RotateScreenSpace
		})
	},
	{
		ETransformGizmoPartIdentifier::RotateXGimbal,
		FPartSet({
			ETransformGizmoPartIdentifier::RotateScreenSpace
		})
	},
	{
		ETransformGizmoPartIdentifier::RotateYGimbal,
		FPartSet({
			ETransformGizmoPartIdentifier::RotateScreenSpace
		})
	},
	{
		ETransformGizmoPartIdentifier::RotateZGimbal,
		FPartSet({
			ETransformGizmoPartIdentifier::RotateScreenSpace
		})
	},
	{
		ETransformGizmoPartIdentifier::RotateArcball,
		FPartSet({
			ETransformGizmoPartIdentifier::RotateScreenSpace
		})
	},
	{
		ETransformGizmoPartIdentifier::RotateScreenSpace,
		FPartSet(FPartSet::FPartRange(
			ETransformGizmoPartIdentifier::RotateXAxis,
			ETransformGizmoPartIdentifier::RotateZGimbal,
			ETransformGizmoPartIdentifier::RotateScreenSpace
		))
	},
	{
		ETransformGizmoPartIdentifier::ScaleXAxis,
		FPartSet(FPartSet::FPartRange(
			ETransformGizmoPartIdentifier::ScaleXAxis,
			ETransformGizmoPartIdentifier::ScaleXZPlanar,
			ETransformGizmoPartIdentifier::ScaleXAxis))
	},
	{
		ETransformGizmoPartIdentifier::ScaleYAxis,
		FPartSet(FPartSet::FPartRange(
			ETransformGizmoPartIdentifier::ScaleXAxis,
			ETransformGizmoPartIdentifier::ScaleXZPlanar,
			ETransformGizmoPartIdentifier::ScaleYAxis))
	},
	{
		ETransformGizmoPartIdentifier::ScaleZAxis,
		FPartSet(FPartSet::FPartRange(
			ETransformGizmoPartIdentifier::ScaleXAxis,
			ETransformGizmoPartIdentifier::ScaleXZPlanar,
			ETransformGizmoPartIdentifier::ScaleZAxis))
	},
	{
		ETransformGizmoPartIdentifier::ScaleXYPlanar,
		FPartSet({
			ETransformGizmoPartIdentifier::ScaleZAxis,
			ETransformGizmoPartIdentifier::ScaleYZPlanar,
			ETransformGizmoPartIdentifier::ScaleXZPlanar})
	},
	{
		ETransformGizmoPartIdentifier::ScaleYZPlanar,
		FPartSet({
			ETransformGizmoPartIdentifier::ScaleXAxis,
			ETransformGizmoPartIdentifier::ScaleXYPlanar,
			ETransformGizmoPartIdentifier::ScaleXZPlanar})
	},
	{
		ETransformGizmoPartIdentifier::ScaleXZPlanar,
		FPartSet({
			ETransformGizmoPartIdentifier::ScaleYAxis,
			ETransformGizmoPartIdentifier::ScaleXYPlanar,
			ETransformGizmoPartIdentifier::ScaleYZPlanar})
	},
	{
		ETransformGizmoPartIdentifier::ScaleUniform,
		FPartSet(FPartSet::FPartRange(
			ETransformGizmoPartIdentifier::ScaleXYPlanar,
			ETransformGizmoPartIdentifier::ScaleXZPlanar))
	},
};

TMap<ETransformGizmoPartIdentifier, UEditorTRSGizmo::FGizmoElementInteraction::FPartSet> UEditorTRSGizmo::FGizmoElementInteraction::InteractGroupParts =
{
	{
		ETransformGizmoPartIdentifier::TranslateXAxis,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateAll})
		},
	{
		ETransformGizmoPartIdentifier::TranslateYAxis,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateAll})
	},
	{
		ETransformGizmoPartIdentifier::TranslateZAxis,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateAll})
		},{
		ETransformGizmoPartIdentifier::TranslateXYPlanar,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateAll,
			ETransformGizmoPartIdentifier::TranslateXAxis,
			ETransformGizmoPartIdentifier::TranslateYAxis})
	},
	{
		ETransformGizmoPartIdentifier::TranslateXYPlanar,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateAll,
			ETransformGizmoPartIdentifier::TranslateXAxis,
			ETransformGizmoPartIdentifier::TranslateYAxis})
	},
	{
		ETransformGizmoPartIdentifier::TranslateYZPlanar,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateAll,
			ETransformGizmoPartIdentifier::TranslateYAxis,
			ETransformGizmoPartIdentifier::TranslateZAxis})
	},
	{
		ETransformGizmoPartIdentifier::TranslateXZPlanar,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateAll,
			ETransformGizmoPartIdentifier::TranslateXAxis,
			ETransformGizmoPartIdentifier::TranslateZAxis})
	},
	{
		ETransformGizmoPartIdentifier::TranslateScreenSpace,
		FPartSet({
			ETransformGizmoPartIdentifier::TranslateAll,
			ETransformGizmoPartIdentifier::TranslateXAxis,
			ETransformGizmoPartIdentifier::TranslateYAxis,
			ETransformGizmoPartIdentifier::TranslateZAxis,
			ETransformGizmoPartIdentifier::TranslateScreenSpace})
	},
	{
		ETransformGizmoPartIdentifier::ScaleXYPlanar,
		FPartSet({
			ETransformGizmoPartIdentifier::ScaleXAxis,
			ETransformGizmoPartIdentifier::ScaleYAxis,
			ETransformGizmoPartIdentifier::ScaleUniform})
	},
	{
		ETransformGizmoPartIdentifier::ScaleYZPlanar,
		FPartSet({
			ETransformGizmoPartIdentifier::ScaleYAxis,
			ETransformGizmoPartIdentifier::ScaleZAxis,
			ETransformGizmoPartIdentifier::ScaleUniform})
	},
	{
		ETransformGizmoPartIdentifier::ScaleXZPlanar,
		FPartSet({
			ETransformGizmoPartIdentifier::ScaleXAxis,
			ETransformGizmoPartIdentifier::ScaleZAxis,
			ETransformGizmoPartIdentifier::ScaleUniform})
	},
	{
		ETransformGizmoPartIdentifier::ScaleUniform,
		FPartSet(FPartSet::FPartRange(
			ETransformGizmoPartIdentifier::ScaleXAxis,
			ETransformGizmoPartIdentifier::ScaleXZPlanar))
	},
};
#pragma endregion FGizmoElementInteraction

FTransformGizmoInteraction::FTransformGizmoInteraction()
{
	IndirectModifyX = FInputChord(EModifierKey::Control, EKeys::LeftMouseButton);
	IndirectModifyY = FInputChord(EModifierKey::Control, EKeys::MiddleMouseButton);
	IndirectModifyZ = FInputChord(EModifierKey::Control, EKeys::RightMouseButton);
}

void UEditorTRSGizmo::Setup()
{
	if (IsValid(GizmoElementRoot))
	{
		return;
	}

	UInteractiveGizmo::Setup();

	using namespace UE::Editor::InteractiveToolsFramework;

	Profiler = MakeShared<FTransformGizmoProfiler>();

	SAssignNew(DirectionalCursorWidget, SGizmoCursor)
		.Image(UE::Editor::InteractiveToolsFramework::Private::FEditorInteractiveToolsFrameworkStyle::Get().GetBrush("Cursor.ArrowLeftRight"))
		.ColorAndOpacity(FLinearColor::Black)
		.Rotation_UObject(this, &UEditorTRSGizmo::GetCursorRotation);

	SetupBehaviors();
	SetupIndirectBehaviors();
	SetupMaterials();
	SetupOnHoverFunctions();
	SetupOnClickFunctions();

	DebugProvider = NewObject<UGizmoElementDebugProvider>();
	DebugProvider->Setup();

	// @todo: Gizmo element construction will be moved to the UEditorTransformGizmoBuilder to decouple
	// the rendered elements from the transform gizmo.
	GizmoElementRoot = NewObject<UGizmoElementGroup>();
	GizmoElementRoot->SetConstantScale(true);
	GizmoElementRoot->SetHoverMaterial(HoverAxisMaterial);
	GizmoElementRoot->SetSelectMaterial(SelectAxisMaterial);
	GizmoElementRoot->SetInteractMaterial(InteractAxisMaterial);
	GizmoElementRoot->SetHoverLineColor(Style.HoverColor);
	GizmoElementRoot->SetSelectVertexColor(Style.SelectColor);
	GizmoElementRoot->SetInteractLineColor(Style.InteractColor);

	// the main gimbal rotation element that manages the three gimbal rotation axis as a group
	RotateGimbalElement = NewObject<UGizmoElementGimbal>();
	RotateGimbalElement->SetHoverMaterial(HoverAxisMaterial);
	RotateGimbalElement->SetSelectMaterial(SelectAxisMaterial);
	RotateGimbalElement->SetInteractMaterial(InteractAxisMaterial);
	RotateGimbalElement->SetHoverLineColor(Style.HoverColor);
	RotateGimbalElement->SetInteractLineColor(Style.InteractColor);
	GizmoElementRoot->Add(RotateGimbalElement);

	UpdateElements();

	bInInteraction = false;

	SetModeLastHitPart(EGizmoTransformMode::None, ETransformGizmoPartIdentifier::Default);
	SetModeLastHitPart(EGizmoTransformMode::Translate, ETransformGizmoPartIdentifier::TranslateScreenSpace);
	SetModeLastHitPart(EGizmoTransformMode::Rotate, ETransformGizmoPartIdentifier::RotateArcball);
	SetModeLastHitPart(EGizmoTransformMode::Scale, ETransformGizmoPartIdentifier::ScaleUniform);
}

void UEditorTRSGizmo::SetupBehaviors()
{
	// Add default mouse hover behavior
	UMouseHoverBehavior* HoverBehavior = NewObject<UMouseHoverBehavior>();
	HoverBehavior->Initialize(this);
	HoverBehavior->SetDefaultPriority(FInputCapturePriority(FInputCapturePriority::DEFAULT_GIZMO_PRIORITY));
	AddInputBehavior(HoverBehavior);

	// Add default mouse input behavior
	USingleClickAndDragBehavior* MouseBehavior = NewObject<USingleClickAndDragBehavior>();
	MouseBehavior->bBeginDragIfClickTargetNotHit = false;
	MouseBehavior->Initialize(this);
	MouseBehavior->SetDefaultPriority(FInputCapturePriority(FInputCapturePriority::DEFAULT_GIZMO_PRIORITY));
	AddInputBehavior(MouseBehavior);

	// Listen to selection changes, so we can interrupt interaction if nothing is selected
	if (const UInteractiveGizmoManager* const GizmoManager = GetGizmoManager())
	{
		if (const UContextObjectStore* const ContextObjectStore = GizmoManager->GetContextObjectStore())
		{
			if (IAssetEditorContextInterface* AssetEditorContext = ContextObjectStore->FindContext<IAssetEditorContextInterface>())
			{
				if (UTypedElementSelectionSet* SelectionSet = AssetEditorContext->GetMutableSelectionSet())
				{
					SelectionSet->OnChanged().AddUObject(this, &UEditorTRSGizmo::OnSelectionChanged);
				}
			}
		}
	}
}

void UEditorTRSGizmo::SetupIndirectBehaviors()
{
	static constexpr int INDIRECT_GIZMO_PRIORITY = FInputCapturePriority::DEFAULT_GIZMO_PRIORITY-1;

	// When bCtrlMiddleDoesY we want Ctrl + LMB + RMB to trigger indirect uniform scaling
	ULocalViewportClickDragBehavior* UniformScaleIndirectBehavior = NewObject<ULocalViewportClickDragBehavior>();
	UniformScaleIndirectBehavior->Initialize();
	UniformScaleIndirectBehavior->SetDefaultPriority(UE::Editor::ViewportInteractions::DRAG_PRIORITY);
	UniformScaleIndirectBehavior->SetDragConfirmedPriority(INDIRECT_GIZMO_PRIORITY);
	UniformScaleIndirectBehavior->EnableButton(EKeys::LeftMouseButton);
	UniformScaleIndirectBehavior->EnableButton(EKeys::RightMouseButton);
	UniformScaleIndirectBehavior->ModifierCheckFunc = FInputDeviceState::IsCtrlKeyDown;
	UniformScaleIndirectBehavior->SetRequireAllButtons(true);
	UniformScaleIndirectBehavior->CanBeginClickDragFunc = [this](const FInputDeviceRay&)
	{
		static const FInputRayHit InvalidRayHit;
		static const FInputRayHit ValidRayHit(TNumericLimits<double>::Max());
		return bCtrlMiddleDoesY && CurrentMode == EGizmoTransformMode::Scale && CanInteract() ? ValidRayHit : InvalidRayHit;
	};
	UniformScaleIndirectBehavior->OnDragStartFunc = [this](const FInputDeviceRay& InDragStartPos)
	{
		bIndirectManipulation = true;
		LastHitPart = ETransformGizmoPartIdentifier::ScaleUniform;
		return OnClickPress(InDragStartPos);
	};
	UniformScaleIndirectBehavior->OnClickDragFunc = [this](const FInputDeviceRay& InDragPos)
	{
		bIndirectManipulation = true;
		return OnClickDrag(InDragPos);
	};
	UniformScaleIndirectBehavior->OnDragEndFunc = [this](const FInputDeviceRay& InDragEndPos)
	{
		bIndirectManipulation = false;
		return OnClickRelease(InDragEndPos, true);
	};
	UniformScaleIndirectBehavior->OnTerminateFunc = [this]()
	{
		bIndirectManipulation = false;
		return OnTerminateDragSequence();
	};
	AddInputBehavior(UniformScaleIndirectBehavior);

	// Add middle mouse input behavior for indirect manipulation
	ULocalViewportClickDragBehavior* MiddleClickDragBehavior = NewObject<ULocalViewportClickDragBehavior>();
	MiddleClickDragBehavior->Initialize();
	MiddleClickDragBehavior->SetDefaultPriority(UE::Editor::ViewportInteractions::DRAG_PRIORITY);
	MiddleClickDragBehavior->SetDragConfirmedPriority(INDIRECT_GIZMO_PRIORITY);
	MiddleClickDragBehavior->EnableButton(EKeys::MiddleMouseButton);
	MiddleClickDragBehavior->CanBeginClickDragFunc = [this](const FInputDeviceRay&)
	{
		static const FInputRayHit InvalidRayHit;
		static const FInputRayHit ValidRayHit(TNumericLimits<double>::Max());
		return CanInteract() ? ValidRayHit : InvalidRayHit;
	};
	MiddleClickDragBehavior->OnDragStartFunc = [this](const FInputDeviceRay& InDragStartPos)
	{
		bIndirectManipulation = true;
		// Check if scaling should always be uniform
		if (CurrentMode == EGizmoTransformMode::Scale && !bCtrlMiddleDoesY)
		{
			LastHitPart = ETransformGizmoPartIdentifier::ScaleUniform;
		}
		else if (LastHitPart == ETransformGizmoPartIdentifier::Default)
		{
			LastHitPart = GetCurrentModeLastHitPart();
		}
		return OnClickPress(InDragStartPos);
	};
	MiddleClickDragBehavior->OnClickDragFunc = [this](const FInputDeviceRay& InDragPos)
	{
		bIndirectManipulation = true;
		return OnClickDrag(InDragPos);
	};
	MiddleClickDragBehavior->OnDragEndFunc = [this](const FInputDeviceRay& InDragEndPos)
	{
		bIndirectManipulation = false;
		return OnClickRelease(InDragEndPos, true);
	};
	MiddleClickDragBehavior->OnTerminateFunc = [this]()
	{
		bIndirectManipulation = false;
		return OnTerminateDragSequence();
	};
	// disable ctrl + mmb for that behavior?
	MiddleClickDragBehavior->ModifierCheckFunc = [this](const FInputDeviceState& InputState)
	{
		// Persistent handle selection MUST be enabled for this to even work
		return Interaction.bPersistHandleSelection && (!bCtrlMiddleDoesY || !FInputDeviceState::IsCtrlKeyDown(InputState))
			&& !FInputDeviceState::IsAltKeyDown(InputState);
	};
	AddInputBehavior(MiddleClickDragBehavior);

	// Add left/right mouse input behavior for indirect manipulation
	IndirectClickDragBehavior = NewObject<ULocalViewportClickDragBehavior>();
	IndirectClickDragBehavior->Initialize();
	IndirectClickDragBehavior->EnableButton(EKeys::LeftMouseButton);
	IndirectClickDragBehavior->SetDefaultPriority(UE::Editor::ViewportInteractions::DRAG_PRIORITY);
	IndirectClickDragBehavior->SetDragConfirmedPriority(INDIRECT_GIZMO_PRIORITY);
	if (bCtrlMiddleDoesY)
	{
		IndirectClickDragBehavior->EnableButton(EKeys::MiddleMouseButton);
	}
	IndirectClickDragBehavior->EnableButton(EKeys::RightMouseButton);
	IndirectClickDragBehavior->ModifierCheckFunc = FInputDeviceState::IsCtrlKeyDown;
	IndirectClickDragBehavior->CanBeginClickDragFunc = [this](const FInputDeviceRay&)
	{
		static const FInputRayHit InvalidRayHit;
		static const FInputRayHit ValidRayHit(TNumericLimits<double>::Max());
		return CanInteract() ? ValidRayHit : InvalidRayHit;
	};
	IndirectClickDragBehavior->OnDragStartFunc = [this](const FInputDeviceRay& InDragStartPos)
	{
		bIndirectManipulation = true;
		// Check if scaling should always be uniform
		if (CurrentMode == EGizmoTransformMode::Scale && !bCtrlMiddleDoesY)
		{
			LastHitPart = ETransformGizmoPartIdentifier::ScaleUniform;
		}
		else if (LastHitPart == ETransformGizmoPartIdentifier::Default)
		{
			LastHitPart = GetCurrentModeLastHitPart();
		}
		return OnClickPress(InDragStartPos);
	};
	IndirectClickDragBehavior->OnClickDragFunc = [this](const FInputDeviceRay& InDragPos)
	{
		bIndirectManipulation = true;
		return OnClickDrag(InDragPos);
	};
	IndirectClickDragBehavior->OnDragEndFunc = [this](const FInputDeviceRay& InDragEndPos)
	{
		bIndirectManipulation = false;
		return OnClickRelease(InDragEndPos, true);
	};
	IndirectClickDragBehavior->OnTerminateFunc = [this]()
	{
		bIndirectManipulation = false;
		return OnTerminateDragSequence();
	};

	auto GetAxis = [this](const FInputDeviceState& InInput)
	{
		const bool bAddX = InInput.Mouse.Left.bDown;
		if (bCtrlMiddleDoesY)
		{
			const bool bAddY = InInput.Mouse.Middle.bDown;
			const bool bAddZ = InInput.Mouse.Right.bDown;
			return bAddX ? EAxis::X : bAddY ? EAxis::Y : bAddZ ? EAxis::Z : EAxis::None;
		}
		const bool bAddY = InInput.Mouse.Right.bDown;
		return bAddX && bAddY ? EAxis::Z : bAddX ? EAxis::X : bAddY ? EAxis::Y : EAxis::None;
	};

	auto GetHitPart = [this](const EAxis::Type InAxis)
	{
		static constexpr ETransformGizmoPartIdentifier TranslateIds [4] = {
			ETransformGizmoPartIdentifier::Default,
			ETransformGizmoPartIdentifier::TranslateXAxis,
			ETransformGizmoPartIdentifier::TranslateYAxis,
			ETransformGizmoPartIdentifier::TranslateZAxis};
			
		static constexpr ETransformGizmoPartIdentifier RotateIds [4] = {
			ETransformGizmoPartIdentifier::Default,
			ETransformGizmoPartIdentifier::RotateXAxis,
			ETransformGizmoPartIdentifier::RotateYAxis,
			ETransformGizmoPartIdentifier::RotateZAxis};

		static constexpr ETransformGizmoPartIdentifier ScaleIds [4] = {
			ETransformGizmoPartIdentifier::Default,
			ETransformGizmoPartIdentifier::ScaleXAxis,
			ETransformGizmoPartIdentifier::ScaleYAxis,
			ETransformGizmoPartIdentifier::ScaleZAxis};

		static constexpr ETransformGizmoPartIdentifier GimbalIds [4] = {
			ETransformGizmoPartIdentifier::Default,
			ETransformGizmoPartIdentifier::RotateXGimbal,
			ETransformGizmoPartIdentifier::RotateYGimbal,
			ETransformGizmoPartIdentifier::RotateZGimbal};

		switch (CurrentMode)
		{
		case EGizmoTransformMode::Translate: return TranslateIds[InAxis];
		case EGizmoTransformMode::Rotate: return bGimbalRotationMode ? GimbalIds[InAxis] : RotateIds[InAxis];
		case EGizmoTransformMode::Scale: return ScaleIds[InAxis];
		default: break;
		}
		return ETransformGizmoPartIdentifier::Default;
	};

	IndirectClickDragBehavior->OnStateUpdatedFunc = [this, GetAxis, GetHitPart](const FInputDeviceState& Input)
	{
		// Disable indirect if the current axis is none
		const EAxis::Type Axis = GetAxis(Input);
		if (Axis == EAxis::None)
		{
			bIndirectManipulation = false;
			return;
		}

		bIndirectManipulation = true;

		const ETransformGizmoPartIdentifier HitPart = GetHitPart(Axis);
		if (HitPart != GetCurrentModeLastHitPart())
		{
			UpdateInteractingState(false, GetCurrentModeLastHitPart(), true);

			UpdateSelectedState(true, HitPart, true);
			UpdateInteractingState(true, HitPart, true);

			// Reinitialize OnClickPress data
			LastHitPart = HitPart;
			const uint8 HitPartIndex = static_cast<uint8>(LastHitPart);
			if (OnClickPressFunctions.IsValidIndex(HitPartIndex) && OnClickPressFunctions[HitPartIndex])
			{
				Invoke(OnClickPressFunctions[HitPartIndex], this, IndirectClickDragBehavior->GetDeviceRay(Input));
			}
		}
	};
	AddInputBehavior(IndirectClickDragBehavior);
}

void UEditorTRSGizmo::SetupMaterials()
{
	UpdateMaterials();
}

void UEditorTRSGizmo::Render(IToolsContextRenderAPI* RenderAPI)
{
	if (CanInteract() && GizmoElementRoot && RenderAPI && RenderAPI->GetSceneView())
	{
		UGizmoElementBase::FRenderTraversalState RenderState;
		
		RenderState.Initialize(UE::GizmoRenderingUtil::FSceneViewWrapper(*RenderAPI->GetSceneView()), GetGizmoTransform(), RenderAPI->GetCameraState().DPIScale);

		bool bRenderGizmos = IsVisible();
		if (GizmoLocals::DoDebugDraw())
		{
			bRenderGizmos &= GetDefault<UEditorTRSSettings>()->Debug.bDrawGizmos;	
		}

		if (bRenderGizmos)
		{
			Profiler->BeginScoped(UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::RenderName);
			GizmoElementRoot->Render(RenderAPI, RenderState);	
		}

		DrawDebug(nullptr, RenderAPI, RenderState.PixelToWorldScale);
	}
}

void UEditorTRSGizmo::DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI)
{
	if (CanInteract() && GizmoElementRoot && RenderAPI && RenderAPI->GetSceneView())
	{
		UGizmoElementBase::FRenderTraversalState RenderState;
		RenderState.Initialize(UE::GizmoRenderingUtil::FSceneViewWrapper(*RenderAPI->GetSceneView()), GetGizmoTransform());

		bool bRenderGizmos = true;
		if (GizmoLocals::DoDebugDraw())
		{
			bRenderGizmos = GetDefault<UEditorTRSSettings>()->Debug.bDrawGizmos;	
		}

		if (bRenderGizmos)
		{
			Profiler->BeginScoped(UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::DrawHUDName);
			GizmoElementRoot->DrawHUD(Canvas, RenderAPI, RenderState);
		}

		DrawDebug(Canvas, RenderAPI, RenderState.PixelToWorldScale);
	}
}

TSharedPtr<SWidget> UEditorTRSGizmo::GetCursorWidget(const ETransformGizmoPartIdentifier InHitPartId) const
{
	// @note: all custom cursor widgets currently only occur when interacting
	if (!bInInteraction)
	{
		return nullptr;
	}
	
	switch (CurrentMode)
	{
	case EGizmoTransformMode::Translate:
		break;

	case EGizmoTransformMode::Rotate:
	{
		if (InHitPartId != ETransformGizmoPartIdentifier::RotateArcball
			&& !bIndirectManipulation
			&& (RotateMode == EAxisRotateMode::Arc || RotateMode == EAxisRotateMode::ScreenArc))
		{
			return DirectionalCursorWidget;
		}
	}
	break;

	case EGizmoTransformMode::Scale:
		break;

	case EGizmoTransformMode::None:
	default:
		break;
	}

	return nullptr;
}

float UEditorTRSGizmo::GetCursorRotation() const
{
	return CursorRotation;
}

void UEditorTRSGizmo::UpdateCursorRotation(const FInputDeviceRay& InPressPos)
{
	auto GetHitPointOnPlane = [&](FVector& OutHitPoint) -> bool
	{
		FVector::FReal HitDepth;
		if (!GetRayParamIntersectionWithInteractionPlane(InPressPos, HitDepth))
		{
			return false;
		}

		OutHitPoint = InPressPos.WorldRay.Origin + InPressPos.WorldRay.Direction * HitDepth;

		return true;
	};

	auto GetCursorRotation3D = [&](const FVector& InPointOnPlane, const double InAngleOffsetRad = 0.0) // ie. add 90deg to the result
	{
		const FVector OriginToCursor = (InPointOnPlane - InteractionPlanarOrigin).GetSafeNormal();
		const FVector CursorDirection = OriginToCursor ^ InteractionPlanarNormal;

		const FVector CursorDirectionScreenSpace = GizmoViewContext->ViewMatrices.GetViewMatrix().TransformVector(CursorDirection);

		const double SignedAngle = FMath::Atan2(-CursorDirectionScreenSpace.Y, CursorDirectionScreenSpace.X) + InAngleOffsetRad;

		// Update Debug
		{
			DebugData.CursorDirectionWS = CursorDirection;
			DebugData.CursorDirectionSS = FVector2D(CursorDirectionScreenSpace.X, -CursorDirectionScreenSpace.Y);
		}

		return SignedAngle;
	};

	auto GetCursorRotation2D = [&](const FVector2D& InCursorPosition, const double InAngleOffsetRad = 0.0) // ie. add 90deg to the result
	{
		const FVector2D OriginToCursor = (InCursorPosition - InteractionScreenObjectPos2D).GetSafeNormal();

		const double SignedAngle = FMath::Atan2(OriginToCursor.Y, OriginToCursor.X) + InAngleOffsetRad;

		// Update Debug
		{
			DebugData.CursorDirectionWS = FVector::ZeroVector;
			DebugData.CursorDirectionSS = FVector2D(OriginToCursor.X, -OriginToCursor.Y);
		}

		return SignedAngle;
	};

	switch (CurrentMode)
	{
	case EGizmoTransformMode::Translate:
		break;

	case EGizmoTransformMode::Rotate:
		{
			FVector HitPoint;
			if (!GetHitPointOnPlane(HitPoint))
			{
				return;
			}

			CursorRotation = GetCursorRotation3D(HitPoint);
		}
		break;

	case EGizmoTransformMode::Scale:
		{
			constexpr double CursorAngleOffset = UE_DOUBLE_HALF_PI; // 90 degrees in radians
			if constexpr (UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::bUseScreenspaceScaling)
			{
				CursorRotation = GetCursorRotation2D(InPressPos.ScreenPosition);
			}
			else
			{
				FVector HitPoint;
				if (!GetHitPointOnPlane(HitPoint))
				{
					return;
				}

				CursorRotation = GetCursorRotation3D(HitPoint, CursorAngleOffset);
			}
		}
		break;

	case EGizmoTransformMode::None:
	default:
		break;
	}
}

void UEditorTRSGizmo::UpdateCursor(const EGizmoElementInteractionState InState, const ETransformGizmoPartIdentifier InHitPartId, const bool bIsExitingState)
{
	// Update Cursor
	if (UToolsContextCursorAPI* CursorAPI = GetGizmoManager()->GetContextObjectStore()->FindContext<UToolsContextCursorAPI>())
	{
		if (bIsExitingState
			&& (InState == EGizmoElementInteractionState::Hovering && !bInInteraction))
		{
			// Always clear when exiting hover state (and not interacting)
			CursorAPI->ClearCursorOverride();
		}
		else
		{
			if (const TSharedPtr<SWidget> CursorWidget = GetCursorWidget(InHitPartId);
				CursorWidget.IsValid())
			{
				CursorAPI->SetCursorOverrideWidget(CursorWidget.ToSharedRef());	
			}
			else if (!CanInteractWithPart(InHitPartId))
			{
				// Clear when the part is not interactable, and a custom cursor widget is not explicitly set
				CursorAPI->ClearCursorOverride();
			}
			else
			{
				constexpr EMouseCursor::Type DefaultHoverCursor = EMouseCursor::CardinalCross;
				constexpr EMouseCursor::Type DefaultInteractionCursor = EMouseCursor::GrabHand;

				EMouseCursor::Type CursorType = bInInteraction ? DefaultInteractionCursor : DefaultHoverCursor;

				switch (CurrentMode)
				{
				case EGizmoTransformMode::Translate:
					break;

				case EGizmoTransformMode::Rotate:
					break;

				case EGizmoTransformMode::Scale:
					break;
				
				case EGizmoTransformMode::None:
				default:
					break;
				}

				CursorAPI->SetCursorOverride(CursorType);
			}
		}
	}
}

void UEditorTRSGizmo::DrawDebug(FCanvas* InCanvas, IToolsContextRenderAPI* RenderAPI, const double InPixelToWorldScale)
{
	if (!GizmoLocals::DoDebugDraw())
	{
		return;
	}

	Profiler->BeginScoped(UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::DrawDebugName);

	using namespace UE::Editor::InteractiveToolsFramework::ToolDataVisualizer;
	using namespace UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals;

	const FGizmoDebugSettings& DebugSettings = GetDefault<UEditorTRSSettings>()->Debug;

	static constexpr float ScreenSpaceHandleRadius = 5.0f;

	const FVector CameraFacingNormal = -RenderAPI->GetSceneView()->GetViewDirection();

	static const FLinearColor ActorStartColor = FLinearColor::Blue.CopyWithNewOpacity(0.5f);
	static const FLinearColor ActorCurrentColor = FLinearColor(0.0f, 1.0f, 1.0f).CopyWithNewOpacity(0.5f);

	static const FLinearColor InteractionStartColor = FLinearColor::Red.CopyWithNewOpacity(0.5f);
	static const FLinearColor InteractionCurrentColor = FLinearColor::Yellow.CopyWithNewOpacity(0.5f);

	// If Canvas is valid, PDI is not
	const bool bHasCanvas = InCanvas != nullptr;
	if (bHasCanvas)
	{
		FIntRect ViewRectI = InCanvas->GetViewRect();
		FBox2D ViewRect = FBox2D(FVector2D(ViewRectI.Min), FVector2D(ViewRectI.Max));
		FVector2D ViewSize = ViewRect.Max - ViewRect.Min;

		constexpr float LabelPadding = 8.0f;
		constexpr float LabelFontHeight = 20.0f;

		int32 RowCount = 1;
		if (DebugSettings.bDrawTiming)
		{
			RowCount += 10;
		}

		auto DrawText = [&ViewSize, InCanvas](const FString& InString, const int32 RowOffset = 0, const FLinearColor& InColor = FLinearColor::Yellow)
		{
			FCanvasTextItem TextItem(
				FVector2D(LabelPadding * 2.0f, ViewSize.Y - ((LabelPadding + LabelFontHeight) * (RowOffset + 1))),
				FText::FromString(InString),
				GEngine->GetMediumFont(),
				InColor);

			TextItem.EnableShadow(FLinearColor::Black, FVector2D(1.0f, 1.0f));
			TextItem.Draw(InCanvas);
		};

		auto DrawTimer = [Profiler = Profiler, DrawText](const FName InTimerName, const int32 InRowOffset = 0, const FLinearColor& InColor = FLinearColor::Yellow)
		{
			const FString ExecutionTime = Profiler->GetAverageExecutionTimeStr(InTimerName);

			DrawText(FString::Printf(TEXT("%s Avg. Time: %s"),
				*InTimerName.ToString(),
				*ExecutionTime), InRowOffset, InColor);
		};

		constexpr float TextBackgroundBoxWidth = 300.0f;
		const float TextBackgroundBoxHeight = (LabelFontHeight + LabelPadding) * RowCount + LabelPadding;

		auto DrawSeparator = [ViewSize, InCanvas](const int32 InRowOffset = 0)
		{
			FCanvasLineItem LineItem(
				FVector2D(LabelPadding, ViewSize.Y - ((LabelPadding + LabelFontHeight) * (InRowOffset + 1)) + LabelFontHeight * 0.5f),
				FVector2D(LabelPadding + TextBackgroundBoxWidth, ViewSize.Y - ((LabelPadding + LabelFontHeight) * (InRowOffset + 1)) + LabelFontHeight * 0.5f));
			LineItem.SetColor(FLinearColor::White.CopyWithNewOpacity(0.5f));
			LineItem.LineThickness = 1.0f;
			LineItem.Draw(InCanvas);
		};

		FCanvasBorderItem TextBackgroundBox(
			FVector2D(LabelPadding, ViewSize.Y - TextBackgroundBoxHeight - LabelPadding),
			GWhiteTexture,
			GWhiteTexture,
			nullptr,
			nullptr,
			nullptr,
			nullptr,
			FVector2D(TextBackgroundBoxWidth, TextBackgroundBoxHeight),
			FLinearColor::Black.CopyWithNewOpacity(0.3f));

		TextBackgroundBox.BlendMode = SE_BLEND_Translucent;
		TextBackgroundBox.Draw(InCanvas);

		// Timing
		if (DebugSettings.bDrawTiming)
		{
			int32 RowCounter = 1;
			DrawTimer(PendingFunctionExecutionName, RowCounter++);
			DrawTimer(GetActiveTransformName, RowCounter++);
			DrawSeparator(RowCounter++);
			DrawTimer(RenderName, RowCounter++);
			DrawTimer(DrawHUDName, RowCounter++);
			DrawTimer(DrawDebugName, RowCounter++);
			DrawSeparator(RowCounter++);

			const FLinearColor ModeTimerColor = FLinearColor::White;
			const FLinearColor ActiveTimerColor = FLinearColor::Green;

			using FPartSet = FGizmoElementInteraction::FPartSet;
			using FPartRange = FPartSet::FPartRange;
			auto GetModeTimerColor = [this, ActiveTimerColor, ModeTimerColor](FPartSet&& InParts)
			{
				bool bIsAnyPartActive = false;
				InParts.ForEachPart([this, &bIsAnyPartActive](ETransformGizmoPartIdentifier PartId)
				{
					if (PartId == GetCurrentModeLastHitPart())
					{
						bIsAnyPartActive = true;
					}
				});

				return bIsAnyPartActive ? ActiveTimerColor : ModeTimerColor;
			};

			switch (CurrentMode)
			{
			case EGizmoTransformMode::Translate:
				DrawTimer(
					DragTranslateAxisName,
					RowCounter++,
					GetModeTimerColor(FPartSet(FPartRange{
					ETransformGizmoPartIdentifier::TranslateXAxis,
					ETransformGizmoPartIdentifier::TranslateZAxis})));

				DrawTimer(
					DragTranslatePlanarName,
					RowCounter++,
					GetModeTimerColor(FPartSet(FPartRange{
					ETransformGizmoPartIdentifier::TranslateXYPlanar,
					ETransformGizmoPartIdentifier::TranslateXZPlanar})));

				DrawTimer(
					DragTranslateUniformName,
					RowCounter++,
					GetModeTimerColor(FPartSet({ ETransformGizmoPartIdentifier::TranslateScreenSpace })));

				break;

			case EGizmoTransformMode::Rotate:
				DrawTimer(
					DragRotateAxisName,
					RowCounter++,
					GetModeTimerColor(FPartSet(FPartRange{
						ETransformGizmoPartIdentifier::RotateXAxis,
						ETransformGizmoPartIdentifier::RotateZAxis})));

				DrawTimer(
					DragRotateArcBallName,
					RowCounter++,
					GetModeTimerColor(FPartSet({ ETransformGizmoPartIdentifier::RotateArcball })));

				DrawTimer(
					DragRotateScreenName,
					RowCounter++,
					GetModeTimerColor(FPartSet({ ETransformGizmoPartIdentifier::RotateScreenSpace })));

				break;

			case EGizmoTransformMode::Scale:
				DrawTimer(
					DragScaleAxisName,
					RowCounter++,
					GetModeTimerColor(FPartSet(FPartRange{
						ETransformGizmoPartIdentifier::ScaleXAxis,
						ETransformGizmoPartIdentifier::ScaleZAxis})));

				DrawTimer(
					DragScalePlanarName,
					RowCounter++,
					GetModeTimerColor(FPartSet(FPartRange({
						ETransformGizmoPartIdentifier::ScaleXYPlanar,
						ETransformGizmoPartIdentifier::ScaleXZPlanar}))));

				DrawTimer(
					DragScaleUniformName,
					RowCounter++,
					GetModeTimerColor(FPartSet({ ETransformGizmoPartIdentifier::ScaleUniform })));
	
				break;

			case EGizmoTransformMode::None:
			case EGizmoTransformMode::Max:
			default:
				break;
			}
		}

		if (!DebugData.DebugString.IsEmpty())
		{
			DrawText(DebugData.DebugString, 0);
		}

		if (DebugSettings.bDrawCursor)
		{
			// X
			{
				FVector2D Start(DebugData.InteractionScreenPos.X, 0.0f);
				FVector2D End(DebugData.InteractionScreenPos.X, 1.0f * ViewSize.Y);

				FCanvasLineItem LineItem(Start, End);
				LineItem.SetColor(InteractionCurrentColor);
				LineItem.LineThickness = 1.0f;

				InCanvas->DrawItem(LineItem);
			}

			// Y
			{
				FVector2D Start(0.0f, DebugData.InteractionScreenPos.Y);
				FVector2D End(1.0f * ViewSize.X,DebugData.InteractionScreenPos.Y);

				FCanvasLineItem LineItem(Start, End);
				LineItem.SetColor(InteractionCurrentColor);
				LineItem.LineThickness = 1.0f;

				InCanvas->DrawItem(LineItem);
			}

			// Rotation Direction
			{				
				FVector2D Start(DebugData.InteractionScreenPos);
				FVector2D End = DebugData.InteractionScreenPos + DebugData.CursorDirectionSS * 50.0f;

				FCanvasLineItem LineItem(Start, End);
				LineItem.SetColor(FLinearColor::Red);
				LineItem.LineThickness = 1.0f;

				InCanvas->DrawItem(LineItem);
			}
		}

		switch (CurrentMode)
		{
		case EGizmoTransformMode::Translate:
			break;

		case EGizmoTransformMode::Rotate:
			{
				constexpr float Size = 8.0f;
				FCanvasNGonItem Pt1(DebugData.Test2D1, FVector2D::One() * Size, 5, FLinearColor::White);
				FCanvasNGonItem Pt2(DebugData.Test2D2, FVector2D::One() * Size, 5, FLinearColor::Red);
				FCanvasNGonItem Pt3(DebugData.Test2D3, FVector2D::One() * Size, 5, FLinearColor::Green);
				
				Pt1.Draw(InCanvas);
				Pt2.Draw(InCanvas);
				Pt3.Draw(InCanvas);
			}
			break;

		case EGizmoTransformMode::Scale:
		{
			FVector BidirectionStartPoint;
			FVector BidirectionEndPoint;

			if (DebugSettings.bDrawCursorRay || DebugSettings.bDrawInputDelta)
			{
				// FCanvasNGonItem Item(DebugData.Test2, FVector2D::One() * 10.0f, 32, FLinearColor::Red);
				// Item.Draw(InCanvas);
				
				constexpr double AxisLength = 500.0;
				const bool bDraw = DebugSettings.bDrawCursorRay;

				FVector2D Start =
					Interaction.ScaleInteraction.DistanceSource == EGizmoElementScaleDistanceSource::FromStart
					? InteractionPlanarStartPoint2D
					: InteractionScreenObjectPos2D;

				Start += InteractionScreenAxisDirection * (InteractionReferencePointOffsetDistance * InteractionStartSign);

				FVector2D End = Start + (InteractionScreenAxisDirection * AxisLength);

				if (bDraw)
				{
					FCanvasLineItem LineItem(Start, End);
					LineItem.SetColor(InteractionStartColor);
					LineItem.LineThickness = 1.0f;

					InCanvas->DrawItem(LineItem);
				}

				// Binormal
				const FVector2D Bidirection(-InteractionScreenAxisDirection.Y, InteractionScreenAxisDirection.X);
				End = Start + (Bidirection * AxisLength);
				Start -= (Bidirection * AxisLength);

				BidirectionStartPoint = FVector(Start, 0.0);
				BidirectionEndPoint = FVector(End, 0.0);

				if (bDraw)
				{
					FCanvasLineItem LineItem = FCanvasLineItem(Start, End);
					LineItem.SetColor(InteractionCurrentColor);
					LineItem.LineThickness = 1.5f;

					InCanvas->DrawItem(LineItem);
				}
			}

			if (DebugSettings.bDrawInputDelta)
			{
				const FVector ScreenPos3D = FVector(InteractionScreenCurrPos, 0.0);

				if (Interaction.ScaleInteraction.DistanceType == EGizmoElementScaleDistanceType::Directional)
				{
					const FVector MirrorLineDirection = (BidirectionEndPoint - BidirectionStartPoint).GetSafeNormal();
					if (!MirrorLineDirection.IsNearlyZero())
					{
						FVector NearestPoint;
						float DistanceToNearestPoint;
						GizmoMath::NearestPointOnLine(BidirectionStartPoint, MirrorLineDirection, ScreenPos3D, NearestPoint, DistanceToNearestPoint);

						FVector2D NearestPoint2D = FVector2D(NearestPoint.X, NearestPoint.Y);

						FCanvasDashedLineItem LineItem(NearestPoint2D, InteractionScreenCurrPos);
						LineItem.SetColor(InteractionStartColor);
						LineItem.LineThickness = 1.5f;
						LineItem.DashLength = 3.0f;
						LineItem.DashGap = 3.0f;

						InCanvas->DrawItem(LineItem);
					}
				}
				else
				{
					FCanvasDashedLineItem LineItem(InteractionScreenObjectPos2D, InteractionScreenCurrPos);
					LineItem.SetColor(InteractionStartColor);
					LineItem.LineThickness = 1.5f;
					LineItem.DashLength = 3.0f;
					LineItem.DashGap = 3.0f;

					InCanvas->DrawItem(LineItem);
				}
			}
		}
		break;

		case EGizmoTransformMode::Max:
		case EGizmoTransformMode::None:
		default:
			break;
		}
	}
	else if (RenderAPI)
	{
		DebugData.TransformCurrent = CurrentTransform;

		if (DebugProvider && GizmoElementRoot && RenderAPI->GetSceneView())
		{
			UGizmoElementBase::FRenderTraversalState RenderState;
			RenderState.Initialize(UE::GizmoRenderingUtil::FSceneViewWrapper(*RenderAPI->GetSceneView()), GetGizmoTransform());

			DebugProvider->Draw(GizmoElementRoot, RenderAPI, RenderState, DebugSettings);
		}

		const uint32 HitPart = static_cast<uint32>(LastHitPart);
		ETransformGizmoPartIdentifier ModeHitPartId = GetCurrentModeLastHitPart();

		switch (CurrentMode)
		{
			case EGizmoTransformMode::Translate:
			{
				if (TranslateGroupElement)
				{
					TranslateGroupElement->DrawDebug(RenderAPI, DebugSettings, HitPart);
				}
			}
			break;

		case EGizmoTransformMode::Rotate:
			{
				if (RotateAxisSetElement)
				{
					RotateAxisSetElement->DrawDebug(RenderAPI, DebugSettings, HitPart);
				}

				if (RotateGimbalElement && bGimbalRotationMode)
				{
					RotateGimbalElement->GetAxisElement<UGizmoElementRotateAxis>(EAxis::X)->DrawDebug(RenderAPI, DebugSettings);
					RotateGimbalElement->GetAxisElement<UGizmoElementRotateAxis>(EAxis::Y)->DrawDebug(RenderAPI, DebugSettings);
					RotateGimbalElement->GetAxisElement<UGizmoElementRotateAxis>(EAxis::Z)->DrawDebug(RenderAPI, DebugSettings);
				}

				if (RotateScreenSpaceElement2 && ModeHitPartId == ETransformGizmoPartIdentifier::RotateScreenSpace)
				{
					RotateScreenSpaceElement2->DrawDebug(RenderAPI, DebugSettings);
				}
			}
			break;

		case EGizmoTransformMode::Scale:
			{
				if (ScaleGroupElement)
				{
					ScaleGroupElement->DrawDebug(RenderAPI, DebugSettings, HitPart);
				}
			}
			break;

		case EGizmoTransformMode::Max:
		case EGizmoTransformMode::None:
		default:
			break;
		}

		// Draw.DrawGrid(
		// 	InteractionPlanarOrigin,
		// 	InteractionPlanarNormal,
		// 	FVector::OneVector * 100,
		// 	FLinearColor::Gray,
		// 	1, false);

		FToolDataVisualizer Draw;
		Draw.BeginFrame(RenderAPI);
		Draw.bDepthTested = false;
		Draw.PointSize = 8.0f;

		// Homography Matrix
		if (false)
		{
			const double Length = 100.0;
			const FVector PlanePointBottomLeft = AlignedInteractionPlane.Origin;
			const FVector PlanePointBottomRight = AlignedInteractionPlane.Origin + AlignedInteractionPlane.GetAxis(1) * Length;
			const FVector PlanePointTopLeft = AlignedInteractionPlane.Origin + AlignedInteractionPlane.GetAxis(2) * Length;
			const FVector PlanePointTopRight = AlignedInteractionPlane.Origin + AlignedInteractionPlane.GetAxis(1) * Length + AlignedInteractionPlane.GetAxis(2) * Length;

			Draw.DrawPoint(PlanePointBottomLeft, FLinearColor::White);
			Draw.DrawPoint(PlanePointTopLeft, FLinearColor::Red);
			Draw.DrawPoint(PlanePointTopRight, FLinearColor::Green);
			Draw.DrawPoint(PlanePointBottomRight, FLinearColor::Blue);
		}

		if (DebugSettings.bDrawCursorRay)
		{
			//Draw.DrawPoint(DebugData.InteractionRay.Origin + DebugData.InteractionRay.Direction * 100.0f, InteractionCurrentColor, 8.0f, false);
		}

		auto DrawAxis = [&](const FVector& InDirection, const FLinearColor& InColor)
		{
			Draw.DrawDirectionalArrow(
				InteractionPlanarOrigin,
				InteractionPlanarOrigin + (InDirection * 100),
				InDirection,
				InColor,
				25.0f,
				0.0f,
				false);
		};

		// Can be used to scale other visualizations to encompass the cursor
		const double OriginCursorDistance = FVector::Distance(InteractionPlanarOrigin, InteractionPlanarCurrPoint);

		// Screen Plane
		if (DebugSettings.bDrawScreenPlane)
		{
			FVector Normal = ScreenPlane.GetAxis(0);
			FVector Side = ScreenPlane.GetAxis(1);
			FVector Up = ScreenPlane.GetAxis(2);
			
			// Plane Normal
			DrawAxis(Normal, FLinearColor::Red);

			// Plane Side
			DrawAxis(Side, FLinearColor::Green);

			// Plane Up
			DrawAxis(Up, FLinearColor::Blue);

			Draw.DrawGrid(
				InteractionPlanarOrigin,
				Normal,
				Side,
				Up,
				FVector::OneVector * 2.5 * OriginCursorDistance,
				FLinearColor::Green,
				1, false);
		}

		// Interaction Plane
		if (DebugSettings.bDrawInteractionPlane)
		{
			// Plane Normal
			DrawAxis(InteractionPlanarNormal, FLinearColor::Red);

			// Plane Side
			DrawAxis(InteractionPlanarAxisX, FLinearColor::Green);

			// Plane Up
			DrawAxis(InteractionPlanarAxisY, FLinearColor::Blue);

			Draw.DrawGrid(
				InteractionPlanarOrigin,
				InteractionPlanarNormal,
				InteractionPlanarAxisX,
				InteractionPlanarAxisY,
				FVector::OneVector * 2.5 * OriginCursorDistance,
				Style.InteractColor,
				1, false);
		}

		// Aligned Interaction Plane
		if (DebugSettings.bDrawAlignedInteractionPlane)
		{
			FVector Normal = AlignedInteractionPlane.GetAxis(0);
			FVector Side = AlignedInteractionPlane.GetAxis(1);
			FVector Up = AlignedInteractionPlane.GetAxis(2);

			// Plane Normal
			DrawAxis(Normal, FLinearColor::Red);

			// Plane Side
			DrawAxis(Side, FLinearColor::Green);

			// Plane Up
			DrawAxis(Up, FLinearColor::Blue);

			Draw.DrawGrid(
				InteractionPlanarOrigin,
				Normal,
				Side,
				Up,
				FVector::OneVector * 2.5 * OriginCursorDistance,
				FLinearColor::Gray,
				1, false);
		}

		// Current Transform
		if (DebugSettings.bDrawLocalTransform)
		{
			DrawAxis(CurrentTransform.GetUnitAxis(EAxis::X), FLinearColor::Red);
			DrawAxis(CurrentTransform.GetUnitAxis(EAxis::Y), FLinearColor::Green);
			DrawAxis(CurrentTransform.GetUnitAxis(EAxis::Z), FLinearColor::Blue);
		}

		// Element Transform
		if (false)
		{
			DrawAxis(AlignedInteractionPlane.GetAxis(0), FLinearColor::Red);
			DrawAxis(AlignedInteractionPlane.GetAxis(1), FLinearColor::Green);
			DrawAxis(AlignedInteractionPlane.GetAxis(2), FLinearColor::Blue);
		}

		// Cursor
		if (DebugSettings.bDrawCursor)
		{
			Draw.DrawPoint(DebugData.Test3, FLinearColor::Blue, 8.0f, false);
		}

		// Cursor
		if (DebugSettings.bDrawCursorRay)
		{
			Draw.DrawPoint(InteractionPlanarCurrPoint, InteractionCurrentColor, 8.0f, false);
			Draw.DrawCircle(DebugData.InteractionStart.GetLocation(), CameraFacingNormal, ScreenSpaceHandleRadius, 16, InteractionStartColor, 0.0f, false);
			// Draw.DrawCircle(InteractionStartOvershoot, CameraFacingNormal, ScreenSpaceHandleRadius, 16, InteractionStartColor, 0.0f, false);
			// Draw.DrawCircle(DebugData.InteractionCurrent.GetLocation(), CameraFacingNormal, ScreenSpaceHandleRadius, 16, InteractionCurrentColor, 0.0f, false);
		}

		switch (CurrentMode)
		{
			case EGizmoTransformMode::Translate:
			{
				// Cursor
				if (DebugSettings.bDrawCursor)
				{
					Draw.DrawCircle(DebugData.InteractionStart.GetLocation(), CameraFacingNormal, ScreenSpaceHandleRadius, 16, InteractionStartColor, 0.0f, false);
                	Draw.DrawCircle(DebugData.InteractionCurrent.GetLocation(), CameraFacingNormal, ScreenSpaceHandleRadius, 16, InteractionCurrentColor, 0.0f, false);
                	Draw.DrawLine(DebugData.InteractionStart.GetLocation(), DebugData.InteractionCurrent.GetLocation(), InteractionCurrentColor, 0.0f, false);		
				}

				// Actual Object
				if (DebugSettings.bDrawInputDelta)
				{
					Draw.DrawCircle(DebugData.TransformStart.GetLocation(), CameraFacingNormal, ScreenSpaceHandleRadius, 16, ActorStartColor, 0.0f, false);
					Draw.DrawCircle(DebugData.TransformCurrent.GetLocation(), CameraFacingNormal, ScreenSpaceHandleRadius, 16, ActorCurrentColor, 0.0f, false);
					Draw.DrawLine(DebugData.TransformStart.GetLocation(), DebugData.TransformCurrent.GetLocation(), ActorCurrentColor, 0.0f, false);
				}

				// Snapping
				if (DebugSettings.bDrawSnapping)
				{
					const FToolContextSnappingConfiguration SnappingSettings = GetGizmoManager()->GetContextQueriesAPI()->GetCurrentSnappingSettings();
					if (SnappingSettings.bEnablePositionGridSnapping)
					{
						FVector Normal = InteractionPlanarNormal;
						FVector Side = InteractionPlanarAxisX;
						FVector Up = InteractionPlanarAxisY;

						if (GetCurrentPartCoordinateSystem() == EToolContextCoordinateSystem::Screen)
						{
							Normal = -GizmoViewContext->GetViewDirection();
							Side = GizmoViewContext->GetViewRight();
							Up = GizmoViewContext->GetViewUp();
						}

						constexpr int32 GridDivisions = 16; // matches FToolDataVisualizer
						const FVector GridSize = SnappingSettings.PositionGridDimensions * GridDivisions;

						Draw.DrawGrid(
							InteractionPlanarOrigin,
							Normal,
							Up,
							Side,
							GridSize,
							FLinearColor::White,
							1,
							false);
					}
				}
			}
			break;

			case EGizmoTransformMode::Rotate:
			{
				// // Rotate mode displays as arcs, etc.
				const float InteractionRadius = static_cast<float>(DebugData.InteractionRadius);
				float ArcAngleMin = static_cast<float>(FMath::RadiansToDegrees(DebugData.InteractionAngleStart));
				float ArcAngleMax = static_cast<float>(FMath::RadiansToDegrees(DebugData.InteractionAngleCurrent));
				
				FVector StartNormal = (DebugData.InteractionStart.GetLocation() - DebugData.TransformStart.GetLocation()).GetSafeNormal();
				FVector InteractionStartOvershoot = DebugData.TransformStart.GetLocation() + (StartNormal * InteractionRadius);

				if (DebugSettings.bDrawInputCorrespondence && LastHitPart != ETransformGizmoPartIdentifier::RotateArcball)
				{
					const double RadialSpacingRad = FMath::DegreesToRadians(30.0f);
					const double Radius = OriginCursorDistance * 1.1f;

					const int32 NumSpokePoints = FMath::FloorToInt32(UE_DOUBLE_TWO_PI / RadialSpacingRad) + 1;

					TArray<FVector> SpokePoints;
					SpokePoints.Reserve(NumSpokePoints);

					for (int32 SpokeIndex = 0; SpokeIndex < NumSpokePoints; ++SpokeIndex)
					{
						const FVector SpokePoint = InteractionPlanarOrigin
							+ (InteractionPlanarAxisX * FMath::Cos(RadialSpacingRad * SpokeIndex)
							+ InteractionPlanarAxisY * FMath::Sin(RadialSpacingRad * SpokeIndex))
							* Radius;

						Draw.DrawLine(
							InteractionPlanarOrigin,
							SpokePoint,
							FLinearColor::White,
							0.0f,
							false);
					}

					Draw.DrawCircle(
						InteractionPlanarOrigin,
						InteractionPlanarNormal,
						Radius,
						128,
						FLinearColor::White,
						0.0f,
						false);
				}

				// Angle
				if (DebugSettings.bDrawLocalTransform)
				{                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                               
					UE::Geometry::FFrame3d PlaneFrame(InteractionPlanarOrigin, InteractionPlanarNormal, InteractionPlanarAxisX, InteractionPlanarAxisY);
					
					float X = FMath::Cos(InteractionCurrAngle);
					float Y = FMath::Sin(InteractionCurrAngle);
					FVector What = FVector(0.0f, X, Y);

					Draw.DrawLine(DebugData.TransformStart.GetLocation(), DebugData.TransformStart.GetLocation() + (What * 100.0f), InteractionCurrentColor, 0.0f, false);
				}

				// Snapping
				if (DebugSettings.bDrawSnapping)
				{
					const FToolContextSnappingConfiguration SnappingSettings = GetGizmoManager()->GetContextQueriesAPI()->GetCurrentSnappingSettings();
					if (SnappingSettings.bEnableRotationGridSnapping)
					{
						FVector Normal = InteractionPlanarNormal;
						FVector Side = InteractionPlanarAxisX;
						FVector Up = InteractionPlanarAxisY;

						if (GetCurrentPartCoordinateSystem() == EToolContextCoordinateSystem::Screen)
						{
							Normal = -GizmoViewContext->GetViewDirection();
							Side = GizmoViewContext->GetViewRight();
							Up = GizmoViewContext->GetViewUp();
						}

						const double StartAngleRad = InteractionStartAngle;
						const double RadialSpacingRad = FMath::DegreesToRadians(SnappingSettings.RotationGridAngles.Pitch);
						const double Radius = InPixelToWorldScale * Style.RotateStyle.AxisStyle.Radius * Style.RotateStyle.AxisStyle.RadiusMultiplier * GetSizeCoefficient();;

						const int32 NumSpokePoints = FMath::FloorToInt32(UE_DOUBLE_TWO_PI / RadialSpacingRad) + 1;

						TArray<FVector> SpokePoints;
						SpokePoints.Reserve(NumSpokePoints);

						for (int32 SpokeIndex = 0; SpokeIndex < NumSpokePoints; ++SpokeIndex)
						{
							const FVector SpokeOffset =
								(Side * FMath::Cos(StartAngleRad + (RadialSpacingRad * SpokeIndex))
								+ Up * FMath::Sin(StartAngleRad + (RadialSpacingRad * SpokeIndex)));

							const FVector SpokeStartPoint = InteractionPlanarOrigin + (SpokeOffset * Radius * 0.75f);
							const FVector SpokeEndPoint = InteractionPlanarOrigin + SpokeOffset * Radius;

							Draw.DrawLine(
								SpokeStartPoint,
								SpokeEndPoint,
								FLinearColor::White,
								0.0f,
								false);
						}
					}
				}
			}
			break;

			case EGizmoTransformMode::Scale:
			{
				const FVector TransformStartLocation = DebugData.TransformStart.GetLocation();
					
				// const float InteractionRadius = static_cast<float>(FVector::Distance(TransformStartLocation, DebugData.InteractionCurrent.GetLocation()));
				const float InteractionRadius = static_cast<float>(FVector::Distance(TransformStartLocation, DebugData.InteractionCurrent.GetLocation()));

				const double StartRadius = FMath::Max(
				UE_DOUBLE_KINDA_SMALL_NUMBER,
				FVector::Distance(InteractionPlanarStartPoint, InteractionPlanarOrigin));

				const double CurrentRadius = FMath::Max(
					UE_DOUBLE_KINDA_SMALL_NUMBER,
					FVector::Distance(InteractionPlanarCurrPoint, InteractionPlanarOrigin));

				FVector StartNormal = (DebugData.InteractionStart.GetLocation() - TransformStartLocation).GetSafeNormal();
				FVector InteractionStartOvershoot = TransformStartLocation + (StartNormal * InteractionRadius);

				// Draw.DrawLine(TransformStartLocation, )

				// Cursor
				if (DebugSettings.bDrawCursor)
				{
					Draw.DrawCircle(DebugData.InteractionStart.GetLocation(), CameraFacingNormal, ScreenSpaceHandleRadius, 16, InteractionStartColor, 0.0f, false);
					// Draw.DrawCircle(InteractionStartOvershoot, CameraFacingNormal, ScreenSpaceHandleRadius, 16, InteractionStartColor, 0.0f, false);
					Draw.DrawCircle(DebugData.InteractionCurrent.GetLocation(), CameraFacingNormal, ScreenSpaceHandleRadius, 16, InteractionCurrentColor, 0.0f, false);

					Draw.DrawPoint(DebugData.Test, FLinearColor::Green, 40.0f, false);
				}

				if (DebugSettings.bDrawInputDelta)
				{
					// Draw.DrawDashedCircle()
					Draw.DrawCircle(TransformStartLocation, DebugData.InteractionPlaneNormal, StartRadius, 128, InteractionStartColor, 0.0f, false);
					Draw.DrawCircle(TransformStartLocation, DebugData.InteractionPlaneNormal, CurrentRadius, 128, InteractionCurrentColor, 0.0f, false);

					// Draw.DrawLine(TransformStartLocation, TransformStartLocation + (DebugData.Test * StartRadius), InteractionStartColor, 4.0f, false);

					// Draw.DrawLine(DebugData.ReferencePoint, InteractionPlanarCurrPoint, FLinearColor::Green, 4.0f, false);
					Draw.DrawLine(TransformStartLocation, TransformStartLocation + (InteractionBidirection * StartRadius), FLinearColor::Green, 2.0f, false);

					if (Interaction.ScaleInteraction.DistanceType == EGizmoElementScaleDistanceType::Directional)
					{
						// GizmoMath::NearestPointOnLine(TransformStartLocation)
						// Draw.DrawDirectionalArrow(TransformStartLocation, DebugData.InteractionCurrent.GetLocation(), CameraFacingNormal, InteractionCurrentColor, 24.0f, 0.0f, false);
						// Draw.DrawCircle(TransformStartLocation, DebugData.InteractionPlaneNormal, InteractionRadius, 128, InteractionCurrentColor, 0.0f, false);
					}
					else
					{
						// Draw.DrawCircle(TransformStartLocation, DebugData.InteractionPlaneNormal, InteractionRadius * 2.0f, 128, InteractionCurrentColor, 0.0f, false);
					}

					// Draw.DrawLine(TransformStartLocation, DebugData.InteractionCurrent.GetLocation(), InteractionStartColor.CopyWithNewOpacity(0.5f), 0.0f, false);
					// Draw.DrawDirectionalArrow(TransformStartLocation, DebugData.InteractionCurrent.GetLocation(), CameraFacingNormal, InteractionCurrentColor, 24.0f, 0.0f, false);
				}

				if (DebugSettings.bDrawInputCorrespondence)
				{
					// Draw 50%, 200% radius
					Draw.DrawCircle(TransformStartLocation, DebugData.InteractionPlaneNormal, StartRadius * 0.5f, 128, FLinearColor::White, 0.0f, false);
					Draw.DrawCircle(TransformStartLocation, DebugData.InteractionPlaneNormal, CurrentRadius * 2.0f, 128, FLinearColor::White, 0.0f, false);

					Draw.DrawPoint(InteractionPlanarStartPoint, FLinearColor::Blue, 20.0f, false);
					Draw.DrawPoint(DebugData.ReferencePoint, FLinearColor::Green, 20.0f, false);
				}

				// Snapping
				if (DebugSettings.bDrawSnapping)
				{
					const FToolContextSnappingConfiguration SnappingSettings = GetGizmoManager()->GetContextQueriesAPI()->GetCurrentSnappingSettings();
					if (SnappingSettings.bEnablePositionGridSnapping)
					{
						FVector Normal = InteractionPlanarNormal;
						FVector Side = InteractionPlanarAxisX;
						FVector Up = InteractionPlanarAxisY;

						if (GetCurrentPartCoordinateSystem() == EToolContextCoordinateSystem::Screen)
						{
							Normal = -GizmoViewContext->GetViewDirection();
							Side = GizmoViewContext->GetViewRight();
							Up = GizmoViewContext->GetViewUp();
						}

						constexpr int32 GridDivisions = 16; // matches FToolDataVisualizer
						const FVector ObjectSize = StartTransform.GetScale3D();
						const float NormalizeLength = InteractionDeltaDivisor;
						const float GizmoSize = InPixelToWorldScale;
						const FVector GridSize = GizmoSize * NormalizeLength * ObjectSize * SnappingSettings.ScaleGridSize * GridDivisions;

						Draw.DrawGrid(
							InteractionPlanarStartPoint,
							Normal,
							Up,
							Side,
							GridSize,
							FLinearColor::White,
							1,
							false);
					}
				}
			}
			break;

			case EGizmoTransformMode::Max:
			case EGizmoTransformMode::None:
			default:
				break;
		}

		Draw.EndFrame();
	}
}

FInputRayHit UEditorTRSGizmo::BeginHoverSequenceHitTest(const FInputDeviceRay& PressPos)
{
	const ETransformGizmoPartIdentifier PreviousHitPart = LastHitPart;
	const FInputRayHit RayHit = UpdateHoveredPart(PressPos);

	if (RayHit.bHit
		&& PreviousHitPart != LastHitPart)
	{
		UpdateCursor(EGizmoElementInteractionState::Hovering, LastHitPart, false);
	}
	
	return RayHit;
}

void UEditorTRSGizmo::OnBeginHover(const FInputDeviceRay& DevicePos)
{
	const FInputRayHit RayHit = UpdateHoveredPart(DevicePos);

	if (RayHit.bHit)
	{
		UpdateCursor(EGizmoElementInteractionState::Hovering, LastHitPart, false);
	}
}

bool UEditorTRSGizmo::OnUpdateHover(const FInputDeviceRay& DevicePos)
{
	const FInputRayHit RayHit = UpdateHoveredPart(DevicePos);

	if (RayHit.bHit)
	{
		UpdateCursorRotation(DevicePos);
	}

	return RayHit.bHit;
}

void UEditorTRSGizmo::OnEndHover()
{
	if (HitTarget)
	{
		if (LastHitPart != ETransformGizmoPartIdentifier::Default)
		{
			UpdateHoverState(false, LastHitPart);
		}

		UpdateCursor(EGizmoElementInteractionState::Hovering, LastHitPart, true);
	}
}

FInputRayHit UEditorTRSGizmo::UpdateHoveredPart(const FInputDeviceRay& PressPos)
{
	using namespace UE::Editor::InteractiveToolsFramework::Private;

	if (!HitTarget)
	{
		return FInputRayHit();
	}

	FInputRayHit RayHit;
	const ETransformGizmoPartIdentifier HitPart = GetHitPartInternal(PressPos, RayHit);

	if (HitPart != LastHitPart)
	{
		if (LastHitPart != ETransformGizmoPartIdentifier::Default)
		{
			UpdateHoverState(false, LastHitPart);
		}

		if (HitPart != ETransformGizmoPartIdentifier::Default)
		{
			UpdateHoverState(true, HitPart);
		}

		LastHitPart = HitPart;
	}

	return RayHit;
}

void UEditorTRSGizmo::UpdateMode()
{
	auto GetTransformMode = [&]()
	{
		if (TransformGizmoSource)
		{
			return TransformGizmoSource->GetGizmoMode();
		}
		
		const EToolContextTransformGizmoMode ActiveGizmoMode = GetGizmoManager()->GetContextQueriesAPI()->GetCurrentTransformGizmoMode();
		switch (ActiveGizmoMode)
		{
			case EToolContextTransformGizmoMode::Translation: return EGizmoTransformMode::Translate;
			case EToolContextTransformGizmoMode::Rotation: return EGizmoTransformMode::Rotate;
			case EToolContextTransformGizmoMode::Scale: return EGizmoTransformMode::Scale;
		}
		return EGizmoTransformMode::None;
	};

	auto GetAxisToDraw = [&]()
	{
		if (TransformGizmoSource)
		{
			return TransformGizmoSource->GetGizmoAxisToDraw(TransformGizmoSource->GetGizmoMode());
		}
		return EAxisList::Type::All;
	};

	const EGizmoTransformMode NewMode = GetTransformMode();
	const EAxisList::Type NewAxisToDraw = GetAxisToDraw();
	
	if (NewMode != CurrentMode)
	{
		EnableMode(CurrentMode, EAxisList::None);
		EnableMode(NewMode, NewAxisToDraw);

		CurrentMode = NewMode;
		CurrentAxisToDraw = NewAxisToDraw;

		// Reset various profilers so that we can see the cost of the new mode
		Profiler->Reset(UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::RenderName);
		Profiler->Reset(UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::DrawHUDName);
		Profiler->Reset(UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::DrawDebugName);
	}
	else if (NewAxisToDraw != CurrentAxisToDraw)
	{
		EnableMode(CurrentMode, NewAxisToDraw);
		CurrentAxisToDraw = NewAxisToDraw;
	}
	else if (CurrentMode == EGizmoTransformMode::Rotate && bGimbalRotationMode != GetRotationContext().bUseExplicitRotator)
	{
		UpdateRotationMode();
	}
}

void UEditorTRSGizmo::UpdateRotationMode()
{
	EnableMode(EGizmoTransformMode::Rotate, CurrentAxisToDraw);

	if (GetCurrentModeLastHitPart() != ETransformGizmoPartIdentifier::Default)
	{
		const ETransformGizmoPartIdentifier PreviousHitPart = GetCurrentModeLastHitPart();

		UpdateInteractingState(false, PreviousHitPart, true);

		ETransformGizmoPartIdentifier NewHitPart = ETransformGizmoPartIdentifier::RotateArcball;

		constexpr uint8 RotateId = static_cast<uint8>(EGizmoTransformMode::Rotate);
		if (bGimbalRotationMode)
		{
			switch (LastHitPartPerMode[RotateId])
			{
			case ETransformGizmoPartIdentifier::RotateXAxis:
				NewHitPart = ETransformGizmoPartIdentifier::RotateXGimbal;
				break;
			case ETransformGizmoPartIdentifier::RotateYAxis:
				NewHitPart = ETransformGizmoPartIdentifier::RotateYGimbal;
				break;
			case ETransformGizmoPartIdentifier::RotateZAxis:
				NewHitPart = ETransformGizmoPartIdentifier::RotateZGimbal;
				break;
			case ETransformGizmoPartIdentifier::RotateScreenSpace:
				NewHitPart = ETransformGizmoPartIdentifier::RotateArcball;
				break;
			default:
				break;
			}
		}
		else
		{
			switch (LastHitPartPerMode[RotateId])
			{
			case ETransformGizmoPartIdentifier::RotateXGimbal:
				NewHitPart = ETransformGizmoPartIdentifier::RotateXAxis;
				break;
			case ETransformGizmoPartIdentifier::RotateYGimbal:
				NewHitPart = ETransformGizmoPartIdentifier::RotateYAxis;
				break;
			case ETransformGizmoPartIdentifier::RotateZGimbal:
				NewHitPart = ETransformGizmoPartIdentifier::RotateZAxis;
				break;
			default:
				break;
			}
		}

		SetModeLastHitPart(CurrentMode, NewHitPart);

		UpdateSelectedState(true, NewHitPart);

		constexpr bool bInInteracting = true, bIdOnly = true;
		UpdateInteractingState(bInInteracting, NewHitPart, bIdOnly);
	}
}

void UEditorTRSGizmo::EnableMode(EGizmoTransformMode InMode, EAxisList::Type InAxisListToDraw)
{
	if (InMode == EGizmoTransformMode::Translate)
	{
		EnableTranslate(InAxisListToDraw);
	}
	else if (InMode == EGizmoTransformMode::Rotate)
	{
		EnableRotate(InAxisListToDraw);
	}
	else if (InMode == EGizmoTransformMode::Scale)
	{
		EnableScale(InAxisListToDraw);
	}
}

void UEditorTRSGizmo::EnableTranslate(EAxisList::Type InAxisListToDraw)
{
	check(GizmoElementRoot);

	const bool bEnableX = static_cast<uint8>(InAxisListToDraw) & static_cast<uint8>(EAxisList::X);
	const bool bEnableY = static_cast<uint8>(InAxisListToDraw) & static_cast<uint8>(EAxisList::Y);
	const bool bEnableZ = static_cast<uint8>(InAxisListToDraw) & static_cast<uint8>(EAxisList::Z);
	const bool bEnableAny = bEnableX || bEnableY || bEnableZ;

	if (!TranslateGroupElement)
	{
		// @todo: get XYZ or LUF?
		TranslateGroupElement = MakeTranslateGroup(EAxisList::XYZ);
		GizmoElementRoot->Add(TranslateGroupElement);
	}

	if (TranslateGroupElement)
	{
		TranslateGroupElement->SetAxisEnabled(InAxisListToDraw);
	}

	if (bEnableAny && TranslateScreenSpaceElement == nullptr)
	{
		TranslateScreenSpaceElement = MakeTranslateScreenSpaceHandle();
		GizmoElementRoot->Add(TranslateScreenSpaceElement);
	}

	if (TranslateScreenSpaceElement)
	{
		TranslateScreenSpaceElement->SetEnabled(bEnableAny);
	}

	EnablePlanarObjects(true, bEnableX, bEnableY, bEnableZ);
}

void UEditorTRSGizmo::EnablePlanarObjects(bool bTranslate, bool bEnableX, bool bEnableY, bool bEnableZ)
{
	check(GizmoElementRoot);

	auto EnablePlanarElement = [this](
		TObjectPtr<UGizmoElementBox>& PlanarElement,
		ETransformGizmoPartIdentifier PartId,
		const FVector& Axis0,
		const FVector& Axis1,
		const FVector& Axis2,
		const FGizmoPerStateValueMaterialVariant& InMaterials,
		bool bEnable)
	{
		if (bEnable && PlanarElement == nullptr)
		{
			PlanarElement = MakePlanarHandleWithMaterials(PartId, Axis0, Axis1, Axis2, InMaterials);
			GizmoElementRoot->Add(PlanarElement);
		}

		if (PlanarElement)
		{
			PlanarElement->SetEnabled(bEnable);
		}
	};

	const bool bEnableXY = bEnableX && bEnableY;
	const bool bEnableYZ = bEnableY && bEnableZ;
	const bool bEnableXZ = bEnableX && bEnableZ;

	const FVector XAxis = FVector::XAxisVector;
	const FVector YAxis = FVector::YAxisVector;
	const FVector ZAxis = FVector::ZAxisVector;

	const FGizmoPerStateValueMaterialVariant GizmoMaterialsX = GetAxisMaterials(EAxis::X);
	const FGizmoPerStateValueMaterialVariant GizmoMaterialsY = GetAxisMaterials(EAxis::Y);
	const FGizmoPerStateValueMaterialVariant GizmoMaterialsZ = GetAxisMaterials(EAxis::Z);

	if (bTranslate)
	{
		EnablePlanarElement(TranslatePlanarXYElement, ETransformGizmoPartIdentifier::TranslateXYPlanar, XAxis, YAxis, ZAxis, GizmoMaterialsZ, bEnableXY);
		EnablePlanarElement(TranslatePlanarYZElement, ETransformGizmoPartIdentifier::TranslateYZPlanar, YAxis, ZAxis, XAxis, GizmoMaterialsX, bEnableYZ);
		EnablePlanarElement(TranslatePlanarXZElement, ETransformGizmoPartIdentifier::TranslateXZPlanar, ZAxis, XAxis, YAxis, GizmoMaterialsY, bEnableXZ);
	}
}

void UEditorTRSGizmo::EnableRotate(EAxisList::Type InAxisListToDraw)
{
	const bool bEnableX = static_cast<uint8>(InAxisListToDraw) & static_cast<uint8>(EAxisList::X);
	const bool bEnableY = static_cast<uint8>(InAxisListToDraw) & static_cast<uint8>(EAxisList::Y);
	const bool bEnableZ = static_cast<uint8>(InAxisListToDraw) & static_cast<uint8>(EAxisList::Z);
	const bool bEnableAll = bEnableX && bEnableY && bEnableZ;

	bGimbalRotationMode = (bEnableX || bEnableY || bEnableZ) && GetRotationContext().bUseExplicitRotator;

	// Default rotation handles
	{
		if (!RotateAxisSetElement)
		{
			// @todo: get XYZ or LUF?
			RotateAxisSetElement = MakeRotateAxisSet(EAxisList::XYZ);
			GizmoElementRoot->Add(RotateAxisSetElement);
		}

		if (RotateAxisSetElement)
		{
			RotateAxisSetElement->SetAxisEnabled(bGimbalRotationMode ? EAxisList::None : InAxisListToDraw);
		}
	}

	// Gimbal rotation handles
	{
		auto EnableRotateElement = [&](TObjectPtr<UGizmoElementRotateAxis>& InOutElement, const ETransformGizmoPartIdentifier InPartId, const EAxis::Type InAxis, const bool bEnableAxis, UGizmoElementGroup* InElementGroup)
		{
			if (bEnableAxis)
			{
				if (!InOutElement)
				{
					InOutElement = MakeRotateAxis(InPartId, InAxis);
					InElementGroup->Add(InOutElement);
				}
			}

			if (InOutElement)
			{
				const bool bEnableElement = bEnableAxis && bGimbalRotationMode;
				InOutElement->SetEnabled(bEnableElement);
			}
		};

		EnableRotateElement(RotateXGimbalElement2, ETransformGizmoPartIdentifier::RotateXGimbal, EAxis::X, bEnableX, RotateGimbalElement);
		EnableRotateElement(RotateYGimbalElement2, ETransformGizmoPartIdentifier::RotateYGimbal, EAxis::Y, bEnableY, RotateGimbalElement);
		EnableRotateElement(RotateZGimbalElement2, ETransformGizmoPartIdentifier::RotateZGimbal, EAxis::Z, bEnableZ, RotateGimbalElement);

		if (RotateGimbalElement && !RotateGimbalElement->GetSubElements().IsEmpty())
		{
			RotateGimbalElement->SetEnabled(bEnableAll && bGimbalRotationMode);
		}
	}

	// screen space & arc ball handles
	if (bEnableAll)
	{
		if (!RotateScreenSpaceElement2)
		{
			RotateScreenSpaceElement2 = MakeRotateScreenSpaceHandle();
			GizmoElementRoot->Add(RotateScreenSpaceElement2);
		}

		if (!RotateArcballElement)
		{
			// @note: radius and color params are unused and overridden by the Style
			RotateArcballElement = MakeArcballCircleHandle(ETransformGizmoPartIdentifier::RotateArcball, 50.0f, FLinearColor::White);
			GizmoElementRoot->Add(RotateArcballElement);
		}
	}
	
	if (RotateScreenSpaceElement2)
    {
        RotateScreenSpaceElement2->SetEnabled(bEnableAll && !bGimbalRotationMode);
    }

    if (RotateArcballElement)
    {
        RotateArcballElement->SetEnabled(bEnableAll);
    }
}

void UEditorTRSGizmo::EnableScale(EAxisList::Type InAxisListToDraw)
{
	check(GizmoElementRoot);

	using namespace UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals;

	const bool bEnableX = static_cast<uint8>(InAxisListToDraw) & static_cast<uint8>(EAxisList::X);
	const bool bEnableY = static_cast<uint8>(InAxisListToDraw) & static_cast<uint8>(EAxisList::Y);
	const bool bEnableZ = static_cast<uint8>(InAxisListToDraw) & static_cast<uint8>(EAxisList::Z);

	if (!ScaleGroupElement)
	{
		// @todo: get XYZ or LUF?
		ScaleGroupElement = MakeScaleGroup(EAxisList::XYZ);
		GizmoElementRoot->Add(ScaleGroupElement);
	}

	if (ScaleGroupElement)
	{
		ScaleGroupElement->SetAxisEnabled(InAxisListToDraw);
		ScaleGroupElement->SetPlanarEnabled(UE::Editor::GizmoMath::GetAxisListFromBools(bEnableX, bEnableY, bEnableZ));
		ScaleGroupElement->SetUniformEnabled(bEnableX || bEnableY || bEnableZ);
	}
}

EToolContextCoordinateSystem UEditorTRSGizmo::GetCoordinateSystem() const
{
	if (TransformGizmoSource)
	{
		return TransformGizmoSource->GetGizmoCoordSystemSpace(); 
	}

	return GetGizmoManager()->GetContextQueriesAPI()->GetCurrentCoordinateSystem();
}

FGizmoPerStateValueMaterialVariant UEditorTRSGizmo::GetAxisMaterials(const EAxis::Type InAxis)
{
	FGizmoPerStateValueMaterialVariant GizmoMaterials;
	GizmoMaterials.Default = FGizmoMaterialVariant{ GetAxisMaterialSolid(InAxis), { } };
	GizmoMaterials.Hover = FGizmoMaterialVariant{ HoverAxisMaterial, { } };
	GizmoMaterials.Select = FGizmoMaterialVariant{ SelectAxisMaterial, { } };
	GizmoMaterials.Interact = FGizmoMaterialVariant{ InteractAxisMaterial, { } };
	GizmoMaterials.Subdue = FGizmoMaterialVariant{ { }, GetAxisMaterialTranslucent(InAxis, true) };

	return GizmoMaterials;
}

FGizmoPerStateValueLinearColor UEditorTRSGizmo::GetAxisColors(const EAxis::Type InAxis) const
{
	return GetAxisColors(EAxisList::FromAxis(InAxis, AxisDisplayInfo::GetAxisDisplayCoordinateSystem()));
}

FGizmoPerStateValueLinearColor UEditorTRSGizmo::GetAxisColors(const EAxisList::Type InAxis) const
{
	using namespace UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals;

	FGizmoPerStateValueLinearColor GizmoColors;
	GizmoColors.Default = GetAxisColor(InAxis, Style);
	GizmoColors.Hover = Style.HoverColor;
	GizmoColors.Select = Style.SelectColor;
	GizmoColors.Interact = Style.InteractColor;
	GizmoColors.Subdue = Style.SubdueColor;

	return GizmoColors;
}

UMaterialInterface* UEditorTRSGizmo::GetAxisMaterialSolid(const EAxis::Type InAxis)
{
	switch (InAxis)
	{
	case EAxis::X:
		return AxisMaterialX;

	case EAxis::Y:
		return AxisMaterialY;

	case EAxis::Z:
		return AxisMaterialZ;

	case EAxis::None:
	default:
		return nullptr;
	}
}

UMaterialInterface* UEditorTRSGizmo::GetAxisMaterialTranslucent(const EAxis::Type InAxis, const bool bInSubdued)
{
	switch (InAxis)
	{
	case EAxis::X:
		return bInSubdued ? AxisMaterialXSubdued : AxisMaterialXTranslucent;

	case EAxis::Y:
		return bInSubdued ? AxisMaterialYSubdued : AxisMaterialYTranslucent;

	case EAxis::Z:
		return bInSubdued ? AxisMaterialZSubdued : AxisMaterialZTranslucent;

	case EAxis::None:
	default:
		return nullptr;
	}
}

void UEditorTRSGizmo::Tick(float DeltaTime)
{
	if (PendingDragFunction)
	{
		Profiler->BeginScoped(UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::PendingFunctionExecutionName);

		PendingDragFunction();
		PendingDragFunction.Reset();
	}

	UpdateMode();

	UpdateCameraAxisSource();

	// update gimbal handle's rotation context
	if (RotateGimbalElement && !RotateGimbalElement->GetSubElements().IsEmpty())
	{
		RotateGimbalElement->RotationContext = GetRotationContext();
	}

	if (ActiveTarget)
	{
		CurrentTransform = GetActiveTransform();
	}
}

void UEditorTRSGizmo::HandleWidgetModeChanged(UE::Widget::EWidgetMode InWidgetMode)
{
	auto GetTransformMode = [InWidgetMode]()
	{
		switch (InWidgetMode)
		{
		case UE::Widget::EWidgetMode::WM_Translate: return EGizmoTransformMode::Translate;
		case UE::Widget::EWidgetMode::WM_Rotate: return EGizmoTransformMode::Rotate;
		case UE::Widget::EWidgetMode::WM_Scale: return EGizmoTransformMode::Scale;
		default: return EGizmoTransformMode::None;
		}
	};
	const EGizmoTransformMode NewMode = GetTransformMode();

	if (CurrentMode != EGizmoTransformMode::None && NewMode == CurrentMode)
	{
		const ETransformGizmoPartIdentifier CurrentModeLastHitPart = GetCurrentModeLastHitPart();
		auto GetModeDefaultHitPart = [NewMode, CurrentModeLastHitPart, bGimbal = bGimbalRotationMode]()
		{
			const bool bIsRotateArcBall = (CurrentModeLastHitPart == ETransformGizmoPartIdentifier::RotateArcball);
			switch (NewMode)
			{
			case EGizmoTransformMode::Translate:
				return ETransformGizmoPartIdentifier::TranslateScreenSpace;
			case EGizmoTransformMode::Rotate:
				return bGimbal ? ETransformGizmoPartIdentifier::RotateArcball : bIsRotateArcBall ? ETransformGizmoPartIdentifier::RotateScreenSpace : ETransformGizmoPartIdentifier::RotateArcball;
			case EGizmoTransformMode::Scale:
				return ETransformGizmoPartIdentifier::ScaleUniform;
			default:
				return ETransformGizmoPartIdentifier::Default;
			}
		};

		const ETransformGizmoPartIdentifier DefaultHitPart = GetModeDefaultHitPart();
		if (DefaultHitPart != CurrentModeLastHitPart)
		{
			using namespace UE::Editor::InteractiveToolsFramework::Private;

			// reset indirect manipulation to default
			ResetSelectedStates(CurrentMode);
			ResetInteractingStates(CurrentMode);
			ResetHoverStates(CurrentMode);

			UpdateSelectedState(true, DefaultHitPart, true);
			UpdateInteractingState(true, DefaultHitPart, true);
			SetModeLastHitPart(CurrentMode, DefaultHitPart);
		}
	}

	LastHitPart = ETransformGizmoPartIdentifier::Default;
}

void UEditorTRSGizmo::OnParametersChanged(const FGizmosParameters& InParameters)
{
	if (InParameters.bCtrlMiddleDoesY != bCtrlMiddleDoesY)
	{
		bCtrlMiddleDoesY = InParameters.bCtrlMiddleDoesY;

		// update CTRL + LMB/MMB/RMB indirect behavior
		if (IndirectClickDragBehavior)
		{
			if (bCtrlMiddleDoesY)
			{
				IndirectClickDragBehavior->EnableButton(EKeys::MiddleMouseButton);
			}
			else
			{
				IndirectClickDragBehavior->DisableButton(EKeys::MiddleMouseButton);
			}
		}
	}

	DefaultRotateMode = InParameters.RotateMode;

	if (const UEditorTRSSettings* Settings = GetDefault<UEditorTRSSettings>())
	{
		SetStyle(Settings->Style);

		Interaction = Settings->Interaction;

		if (GizmoLocals::DoDebugDraw()
			&& !Settings->Debug.bFreezeDelta)
		{
			// Reset previously frozen deltas
			EndDeltas();

			ResetInteractingStates(CurrentMode);
		}
	}

	if (InParameters.bPersistHandleSelection != Interaction.bPersistHandleSelection)
	{
		Interaction.bPersistHandleSelection = InParameters.bPersistHandleSelection;

		// If disabled, clear current selection
		if (!Interaction.bPersistHandleSelection)
		{
			// Temporarily enable selection persistence to allow ResetSelectedStates to work correctly
			Interaction.bPersistHandleSelection = true;

			ResetSelectedStates(EGizmoTransformMode::None); // "None" means all modes

			// Restore to actual setting
			Interaction.bPersistHandleSelection = false;
		}
	}

	UpdateMaterials();
	UpdateElements();
}

UGizmoElementTranslateGroup* UEditorTRSGizmo::MakeTranslateGroup(const EAxisList::Type InAxisList)
{
	using namespace UE::Editor::InteractiveToolsFramework::Private;

	UGizmoElementTranslateGroup* Element = NewObject<UGizmoElementTranslateGroup>();
	Element->SetGizmoViewContext(GizmoViewContext);

	Element->Setup(
		static_cast<uint32>(ETransformGizmoPartIdentifier::TranslateAll),
		InAxisList,
		FTransformGizmoAccessorPrivate::MakeTranslateStyle(Style, TransparentVertexColorMaterial, GetSizeCoefficient()),
		FTransformGizmoAccessorPrivate::MakeTranslateAxisParameters(*this, ETransformGizmoPartIdentifier::TranslateXAxis, EAxis::X),
		FTransformGizmoAccessorPrivate::MakeTranslateAxisParameters(*this, ETransformGizmoPartIdentifier::TranslateYAxis, EAxis::Y),
		FTransformGizmoAccessorPrivate::MakeTranslateAxisParameters(*this, ETransformGizmoPartIdentifier::TranslateZAxis, EAxis::Z));

	if (IAssetEditorContextInterface* AssetEditorContext = GetGizmoManager()->GetContextObjectStore()->FindContext<IAssetEditorContextInterface>())
	{
		if (IToolkitHost* ToolkitHost = AssetEditorContext->GetMutableToolkitHost())
		{
			Element->SetWidgetHost(ToolkitHost);
		}
	}

	UpdateTranslateGroup(Element);

	return Element;
}

void UEditorTRSGizmo::UpdateTranslateGroup(UGizmoElementTranslateGroup* InElement)
{
	if (!InElement)
	{
		return;
	}

	using namespace UE::Editor::InteractiveToolsFramework::Private;

	InElement->SetStyle(
	FTransformGizmoAccessorPrivate::MakeTranslateStyle(Style, TransparentVertexColorMaterial, GetSizeCoefficient()),
		FTransformGizmoAccessorPrivate::MakeTranslateAxisStyleOverride(*this, EAxis::X),
		FTransformGizmoAccessorPrivate::MakeTranslateAxisStyleOverride(*this, EAxis::Y),
		FTransformGizmoAccessorPrivate::MakeTranslateAxisStyleOverride(*this, EAxis::Z));

	InElement->UpdateElements();
}

UGizmoElementScaleGroup* UEditorTRSGizmo::MakeScaleGroup(const EAxisList::Type InAxisList)
{
	using namespace UE::Editor::InteractiveToolsFramework::Private;

	UGizmoElementScaleGroup* Element = NewObject<UGizmoElementScaleGroup>();
	Element->SetGizmoViewContext(GizmoViewContext);

	Element->Setup(
		static_cast<uint32>(ETransformGizmoPartIdentifier::ScaleAll),
		FTransformGizmoAccessorPrivate::MakeScaleStyle(*this, Style, TransparentVertexColorMaterial, GetSizeCoefficient()),
		FTransformGizmoAccessorPrivate::MakeScaleAxisParameters(*this, ETransformGizmoPartIdentifier::ScaleXAxis, EAxis::X),
		FTransformGizmoAccessorPrivate::MakeScaleAxisParameters(*this, ETransformGizmoPartIdentifier::ScaleYAxis, EAxis::Y),
		FTransformGizmoAccessorPrivate::MakeScaleAxisParameters(*this, ETransformGizmoPartIdentifier::ScaleZAxis, EAxis::Z),
		FTransformGizmoAccessorPrivate::MakeScalePlanarParameters(*this, ETransformGizmoPartIdentifier::ScaleXYPlanar, EAxisList::XY, EAxis::Z),
		FTransformGizmoAccessorPrivate::MakeScalePlanarParameters(*this, ETransformGizmoPartIdentifier::ScaleYZPlanar, EAxisList::YZ, EAxis::X),
		FTransformGizmoAccessorPrivate::MakeScalePlanarParameters(*this, ETransformGizmoPartIdentifier::ScaleXZPlanar, EAxisList::XZ, EAxis::Y),
		static_cast<uint32>(ETransformGizmoPartIdentifier::ScaleUniform));

	if (IAssetEditorContextInterface* AssetEditorContext = GetGizmoManager()->GetContextObjectStore()->FindContext<IAssetEditorContextInterface>())
	{
		if (IToolkitHost* ToolkitHost = AssetEditorContext->GetMutableToolkitHost())
		{
			Element->SetWidgetHost(ToolkitHost);
		}
	}

	UpdateScaleGroup(Element);

	return Element;
}

void UEditorTRSGizmo::UpdateScaleGroup(UGizmoElementScaleGroup* InElement)
{
	if (!InElement)
	{
		return;
	}

	using namespace UE::Editor::InteractiveToolsFramework::Private;

	InElement->SetStyle(
		FTransformGizmoAccessorPrivate::MakeScaleStyle(*this, Style, TransparentVertexColorMaterial, GetSizeCoefficient()),
		FTransformGizmoAccessorPrivate::MakeScaleAxisStyleOverride(*this, EAxis::X),
		FTransformGizmoAccessorPrivate::MakeScaleAxisStyleOverride(*this, EAxis::Y),
		FTransformGizmoAccessorPrivate::MakeScaleAxisStyleOverride(*this, EAxis::Z),
		FTransformGizmoAccessorPrivate::MakeScalePlanarStyleOverride(*this, EAxisList::XY, EAxis::Z),
		FTransformGizmoAccessorPrivate::MakeScalePlanarStyleOverride(*this, EAxisList::YZ, EAxis::X),
		FTransformGizmoAccessorPrivate::MakeScalePlanarStyleOverride(*this, EAxisList::XZ, EAxis::Y));

	InElement->SetInteraction(Interaction.ScaleInteraction);

	InElement->UpdateElements();
}

UGizmoElementBox* UEditorTRSGizmo::MakePlanarHandleWithMaterials(ETransformGizmoPartIdentifier InPartId, const FVector& InUpDirection, const FVector& InSideDirection, const FVector& InPlaneNormal,
	const FGizmoPerStateValueMaterialVariant& InMaterials)
{
	FVector UpDirection = InUpDirection;
	FVector SideDirection = InSideDirection;
	if (AxisDisplayInfo::GetAxisDisplayCoordinateSystem() == EAxisList::LeftUpForward)
	{
		if (InPartId == ETransformGizmoPartIdentifier::TranslateXYPlanar || InPartId == ETransformGizmoPartIdentifier::ScaleXYPlanar)
		{
			SideDirection = -SideDirection;
		}
		if (InPartId == ETransformGizmoPartIdentifier::TranslateYZPlanar || InPartId == ETransformGizmoPartIdentifier::ScaleYZPlanar)
		{
			UpDirection = -UpDirection;
		}
	}

	using namespace UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals;

	UGizmoElementBox* BoxElement = NewObject<UGizmoElementBox>();
	BoxElement->SetPartIdentifier(static_cast<uint32>(InPartId), true);
	BoxElement->SetUpDirection(UpDirection);
	BoxElement->SetSideDirection(SideDirection);
	BoxElement->SetViewDependentType(EGizmoElementViewDependentType::Plane);
	BoxElement->SetViewDependentAxis(InPlaneNormal);
	BoxElement->SetViewDependentAngleTol(FMath::DegreesToRadians(5.0f));

	UpdatePlanarHandle(BoxElement, UpDirection, SideDirection, InMaterials);

	return BoxElement;
}

void UEditorTRSGizmo::UpdatePlanarHandle(UGizmoElementBox* InElement, const FVector& InUpDirection, const FVector& InSideDirection, const FGizmoPerStateValueMaterialVariant& InMaterials)
{
	if (!InElement)
	{
		return;
	}

	using namespace UE::Editor::InteractiveToolsFramework;
	ApplyMaterialsToElement(InElement, InMaterials);

	UpdatePlanarHandle(InElement, InUpDirection, InSideDirection);
}

void UEditorTRSGizmo::UpdatePlanarHandle(UGizmoElementBox* InElement, const FVector& InUpDirection, const FVector& InSideDirection)
{
	if (!InElement)
    {
    	return;
    }

    const float SizeCoeff = GetSizeCoefficient();

    FVector PlanarHandleCenter = (InUpDirection + InSideDirection) * (Style.TranslateStyle.PlanarStyle.OffsetFromOrigin) * SizeCoeff;

	InElement->SetCenter(PlanarHandleCenter);
	InElement->SetDimensions(FVector(Style.TranslateStyle.PlanarStyle.Thickness, Style.TranslateStyle.PlanarStyle.Size, Style.TranslateStyle.PlanarStyle.Size) * SizeCoeff);

	InElement->SetHoverVertexColor(Style.HoverColor);
	InElement->SetInteractVertexColor(Style.InteractColor);

	UpdateElement(InElement, Style.TranslateStyle.PlanarStyle);
}

UGizmoElementRectangle* UEditorTRSGizmo::MakeTranslateScreenSpaceHandle()
{
	using namespace UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals;

	UGizmoElementRectangle* RectangleElement = NewObject<UGizmoElementRectangle>();
	RectangleElement->SetPartIdentifier(static_cast<uint32>(ETransformGizmoPartIdentifier::TranslateScreenSpace), true);
	RectangleElement->SetHitPriority(10);
	RectangleElement->SetUpDirection(FVector::UpVector);
	RectangleElement->SetSideDirection(FVector::RightVector);
	RectangleElement->SetCenter(FVector::ZeroVector);
	RectangleElement->SetViewAlignType(EGizmoElementViewAlignType::PointScreen);
	RectangleElement->SetViewAlignAxis(FVector::UpVector);
	RectangleElement->SetViewAlignNormal(-FVector::ForwardVector);
	RectangleElement->SetHitMesh(true);
	RectangleElement->SetDrawMesh(false);
	RectangleElement->SetDrawLine(true);
	RectangleElement->SetHoverLineThicknessMultiplier(1.5f);
	RectangleElement->SetInteractLineThicknessMultiplier(1.5f);
	RectangleElement->SetSelectLineThicknessMultiplier(1.0f);

	UpdateTranslateScreenSpaceHandle(RectangleElement);

	return RectangleElement;
}

void UEditorTRSGizmo::UpdateTranslateScreenSpaceHandle(UGizmoElementRectangle* InElement)
{
	if (!InElement)
	{
		return;
	}

	const float SizeCoeff = GetSizeCoefficient();

	InElement->SetHeight(Style.TranslateStyle.UniformStyle.Size * SizeCoeff);
	InElement->SetWidth(Style.TranslateStyle.UniformStyle.Size * SizeCoeff);

	InElement->SetMaterial(TransparentVertexColorMaterial);
	InElement->SetSubdueMaterial(TransparentVertexColorMaterial);

	InElement->SetLineColor(Style.TranslateStyle.UniformStyle.Colors.Default.Get(Style.GreyColor));
	InElement->SetLineThickness(FMath::Max(Style.MinLineThickness, Style.TranslateStyle.UniformStyle.LineThickness * Style.LineThicknessMultiplier) * SizeCoeff);

	UpdateElement(InElement, Style.TranslateStyle.UniformStyle);
}

UGizmoElementTorus* UEditorTRSGizmo::MakeRotateAxis(ETransformGizmoPartIdentifier InPartId, const FVector& TorusAxis0, const FVector& TorusAxis1, UMaterialInterface* InMaterial)
{
	using namespace UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals;

	UGizmoElementTorus* RotateAxisElement = NewObject<UGizmoElementTorus>();
	RotateAxisElement->SetPartIdentifier(static_cast<uint32>(InPartId), true);
	RotateAxisElement->SetCenter(FVector::ZeroVector);
	RotateAxisElement->SetNumSegments(Style.RotateStyle.AxisStyle.NumSegments);
	RotateAxisElement->SetNumInnerSlices(Style.RotateStyle.AxisStyle.NumInnerSlices);
	RotateAxisElement->SetAxis0(TorusAxis0);
	RotateAxisElement->SetAxis1(TorusAxis1);
	const FVector TorusNormal = RotateAxisElement->GetAxis0() ^ RotateAxisElement->GetAxis1();
	RotateAxisElement->SetPartialType(EGizmoElementPartialType::PartialViewDependent);
	RotateAxisElement->SetPartialStartAngle(0.0f);
	RotateAxisElement->SetPartialEndAngle(UE_PI);
	RotateAxisElement->SetViewDependentAxis(TorusNormal);
	RotateAxisElement->SetViewAlignType(EGizmoElementViewAlignType::Axial);
	RotateAxisElement->SetViewAlignAxialAngleTol(static_cast<float>(UE_DOUBLE_SMALL_NUMBER));
	RotateAxisElement->SetViewAlignAxis(TorusNormal);
	RotateAxisElement->SetViewAlignNormal(TorusAxis1);
	RotateAxisElement->SetMaterial(InMaterial);
	RotateAxisElement->SetSubdueMaterial(InMaterial);
	UpdateRotateAxis(RotateAxisElement);

	return RotateAxisElement;
}

void UEditorTRSGizmo::UpdateRotateAxis(UGizmoElementTorus* InElement)
{
	if (!InElement)
	{
		return;
	}

	const float SizeCoeff = GetSizeCoefficient();

	InElement->SetRadius(((Style.RotateStyle.AxisStyle.Radius * Style.AxisSizeMultiplier)) * SizeCoeff);
	InElement->SetInnerRadius(FMath::Max(Style.MinLineThickness * 0.5f, Style.RotateStyle.AxisStyle.LineThickness * Style.LineThicknessMultiplier) * SizeCoeff);

	InElement->SetHoverLineColor(Style.HoverColor);
	InElement->SetHoverVertexColor(Style.HoverColor);
	InElement->SetInteractLineColor(Style.InteractColor);
	InElement->SetInteractVertexColor(Style.InteractColor);

	UpdateElement(InElement, Style.RotateStyle.AxisStyle);
}

UGizmoElementRotateAxisSet* UEditorTRSGizmo::MakeRotateAxisSet(const EAxisList::Type InAxisList)
{
	using namespace UE::Editor::InteractiveToolsFramework::Private;

	UGizmoElementRotateAxisSet* Element = NewObject<UGizmoElementRotateAxisSet>();
	Element->SetGizmoViewContext(GizmoViewContext);

	Element->Setup(
		InAxisList,
		FTransformGizmoAccessorPrivate::MakeRotateAxisStyle(Style, TransparentVertexColorMaterial, GetSizeCoefficient()),
		FTransformGizmoAccessorPrivate::MakeRotateAxisParameters(*this, ETransformGizmoPartIdentifier::RotateXAxis, EAxis::X),
		FTransformGizmoAccessorPrivate::MakeRotateAxisParameters(*this, ETransformGizmoPartIdentifier::RotateYAxis, EAxis::Y),
		FTransformGizmoAccessorPrivate::MakeRotateAxisParameters(*this, ETransformGizmoPartIdentifier::RotateZAxis, EAxis::Z));

	if (IAssetEditorContextInterface* AssetEditorContext = GetGizmoManager()->GetContextObjectStore()->FindContext<IAssetEditorContextInterface>())
	{
		if (IToolkitHost* ToolkitHost = AssetEditorContext->GetMutableToolkitHost())
		{
			Element->SetWidgetHost(ToolkitHost);
		}
	}

	UpdateRotateAxisSet(Element);

	return Element;
}

void UEditorTRSGizmo::UpdateRotateAxisSet(UGizmoElementRotateAxisSet* InElement)
{
	if (!InElement)
	{
		return;
	}
	
	using namespace UE::Editor::InteractiveToolsFramework::Private;

	InElement->SetStyle(
	FTransformGizmoAccessorPrivate::MakeRotateAxisStyle(Style, TransparentVertexColorMaterial, GetSizeCoefficient()),
		FTransformGizmoAccessorPrivate::MakeRotateAxisStyleOverride(*this, EAxis::X),
		FTransformGizmoAccessorPrivate::MakeRotateAxisStyleOverride(*this, EAxis::Y),
		FTransformGizmoAccessorPrivate::MakeRotateAxisStyleOverride(*this, EAxis::Z));

	InElement->UpdateElements();
}

UGizmoElementRotateAxis* UEditorTRSGizmo::MakeRotateAxis(const ETransformGizmoPartIdentifier InPartId, const EAxis::Type InAxis)
{
	using namespace UE::Editor::InteractiveToolsFramework::Private;

	UGizmoElementRotateAxis* Element = NewObject<UGizmoElementRotateAxis>();

	Element->SetGizmoViewContext(GizmoViewContext);

	const FGizmoPerStateValueMaterialVariant GizmoMaterials = GetAxisMaterials(InAxis);
	const FGizmoPerStateValueLinearColor GizmoColors = GetAxisColors(InAxis);

	Element->Setup(
		static_cast<uint32>(InPartId),
		EAxisList::FromAxis(InAxis),
		FTransformGizmoAccessorPrivate::MakeRotateAxisStyle(
			Style,
			GizmoMaterials,
			GizmoColors,
			GetAxisMaterialTranslucent(InAxis),
			TransparentVertexColorMaterial,
			GetSizeCoefficient()));

	if (IAssetEditorContextInterface* AssetEditorContext = GetGizmoManager()->GetContextObjectStore()->FindContext<IAssetEditorContextInterface>())
	{
		if (IToolkitHost* ToolkitHost = AssetEditorContext->GetMutableToolkitHost())
		{
			Element->SetWidgetHost(ToolkitHost);
		}
	}

	UpdateRotateAxis(Element, InAxis);

	return Element;
}

UGizmoElementTorus* UEditorTRSGizmo::MakeRotateAxis(ETransformGizmoPartIdentifier InPartId, const FVector& TorusAxis0, const FVector& TorusAxis1, UMaterialInterface* InMaterial, UMaterialInterface* InCurrentMaterial)
{
	return UTransformGizmo::MakeRotateAxis(InPartId, TorusAxis0, TorusAxis1, InMaterial, InCurrentMaterial);
}

void UEditorTRSGizmo::UpdateRotateAxis(UGizmoElementRotateAxis* InElement, const EAxis::Type InAxis)
{
	if (!InElement)
	{
		return;
	}
	
	using namespace UE::Editor::InteractiveToolsFramework::Private;

	const FGizmoPerStateValueMaterialVariant GizmoMaterials = GetAxisMaterials(InAxis);
	const FGizmoPerStateValueLinearColor GizmoColors = GetAxisColors(InAxis);

	InElement->SetStyle(
		FTransformGizmoAccessorPrivate::MakeRotateAxisStyle(Style, GizmoMaterials, GizmoColors, GetAxisMaterialTranslucent(InAxis), TransparentVertexColorMaterial, GetSizeCoefficient()));

	InElement->UpdateElements();
}

UGizmoElementArc* UEditorTRSGizmo::MakeRotateAxisArc(ETransformGizmoPartIdentifier InPartId, const FVector& InAxis0, const FVector& InAxis1, UMaterialInterface* InMaterial)
{
	using namespace UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals;

	UGizmoElementArc* RotateArcElement = NewObject<UGizmoElementArc>();
	RotateArcElement->SetPartIdentifier(static_cast<uint32>(InPartId), true);
	RotateArcElement->SetCenter(FVector::ZeroVector);
	RotateArcElement->SetNumSegments(Style.RotateStyle.AxisStyle.NumSegments);
	RotateArcElement->SetAxis0(InAxis0);
	RotateArcElement->SetAxis1(InAxis1);
	const FVector Normal = RotateArcElement->GetAxis0() ^ RotateArcElement->GetAxis1();
	RotateArcElement->SetPartialType(EGizmoElementPartialType::Partial);
	RotateArcElement->SetViewAlignType(EGizmoElementViewAlignType::None);

	RotateArcElement->SetHittableState(false);
	RotateArcElement->SetEnabledForDefaultState(true);
	RotateArcElement->SetEnabledForHoveringState(true);
	RotateArcElement->SetEnabledForInteractingState(true);

	UpdateRotateAxisArc(RotateArcElement, InMaterial);

	return RotateArcElement;
}

void UEditorTRSGizmo::UpdateRotateAxisArc(UGizmoElementArc* InElement, UMaterialInterface* InMaterial)
{
	if (!InElement)
	{
		return;
	}

	const float SizeCoeff = GetSizeCoefficient();

	InElement->SetRadius(((Style.RotateStyle.AxisStyle.Radius * Style.AxisSizeMultiplier)) * SizeCoeff);
	InElement->SetInnerRadius(0.0f); // We want a pizza slice here, so the inner radius is 0

	InElement->SetPartialStartAngle(0.0);
	InElement->SetPartialEndAngle(UE_DOUBLE_TWO_PI);

	InElement->SetMaterial(InMaterial);
	InElement->SetSubdueMaterial(InMaterial);

	InElement->SetHoverLineColor(Style.HoverColor);
	InElement->SetHoverVertexColor(Style.HoverColor);
	InElement->SetInteractLineColor(Style.InteractColor);
	InElement->SetInteractVertexColor(Style.InteractColor);

	UpdateElement(InElement, Style.RotateStyle.AxisStyle);
}

UGizmoElementCircle* UEditorTRSGizmo::MakeArcballCircleHandle(ETransformGizmoPartIdentifier InPartId, float InRadius, const FLinearColor& InColor)
{
	UGizmoElementCircle* Element = NewObject<UGizmoElementCircle>();
	Element->SetPartIdentifier(static_cast<uint32>(InPartId), true);
	Element->SetHitPriority(-10); // Ensure this element is hit after all other candidates are considered
	Element->SetCenter(FVector::ZeroVector);
	Element->SetAxis0(FVector::UpVector);
	Element->SetAxis1(-FVector::RightVector);
	Element->SetViewAlignType(EGizmoElementViewAlignType::PointOnly);
	Element->SetViewAlignNormal(-FVector::ForwardVector);

	// Disable Draw/Hit by default, and toggle below based on the provided flags
	Element->SetDrawMesh(false);
	Element->SetHitMesh(false);
	Element->SetDrawLine(false);
	Element->SetHitLine(false);

	Element->SetEnabledForDefaultState(true);
	Element->SetEnabledForHoveringState(true);
	Element->SetEnabledForInteractingState(true);

	UpdateArcballCircleHandle(Element);

	return Element;
}

void UEditorTRSGizmo::UpdateArcballCircleHandle(UGizmoElementCircle* InElement)
{
	if (!InElement)
	{
		return;
	}

	const float SizeCoeff = GetSizeCoefficient();

	const FLinearColor FillColor = Style.RotateStyle.ArcballStyle.Colors.Default.Get(FLinearColor::White);
	const FLinearColor LineColor = Style.RotateStyle.ArcballStyle.LineColors.Default.Get(FLinearColor::White);

	InElement->SetViewDepthOffset(100.0f); // Push behind all other elements

	// Fill
	{
		InElement->SetDrawMesh(true);
		InElement->SetHitMesh(true);

		InElement->SetVertexColor(FLinearColor::Transparent);
		InElement->SetMaterial(TransparentVertexColorMaterial);

		InElement->SetHoverVertexColor(FillColor);
		InElement->SetHoverMaterial(TransparentVertexColorMaterial);

		InElement->SetInteractVertexColor(FillColor);
		InElement->SetInteractMaterial(TransparentVertexColorMaterial);

		InElement->SetSubdueVertexColor(FLinearColor::Transparent);
		InElement->SetSubdueMaterial(TransparentVertexColorMaterial);

		InElement->SetSelectVertexColor(FillColor);
		InElement->SetSelectMaterial(TransparentVertexColorMaterial);
	}

	// Line
	{
		InElement->SetDrawLine(true);
		InElement->SetHitLine(true);

		InElement->SetLineColor(LineColor);
		InElement->SetHoverLineColor(LineColor);
		InElement->SetInteractLineColor(LineColor);
		InElement->SetSubdueLineColor(LineColor);
		InElement->SetSelectLineColor(LineColor);
	}

	InElement->SetRadius((Style.RotateStyle.ArcballStyle.Radius * Style.AxisSizeMultiplier) * SizeCoeff);
	InElement->SetLineThickness(FMath::Max(Style.MinLineThickness, Style.RotateStyle.AxisStyle.LineThickness * Style.LineThicknessMultiplier));
	InElement->SetHoverLineThicknessMultiplier(Style.HoverLineThicknessMultiplier);
	InElement->SetInteractLineThicknessMultiplier(1.0f);
	InElement->SetSelectLineThicknessMultiplier(1.0f);

	UpdateElement(InElement, Style.RotateStyle.ArcballStyle);
}

UGizmoElementRotateAxis* UEditorTRSGizmo::MakeRotateScreenSpaceHandle()
{
	using namespace UE::Editor::InteractiveToolsFramework::Private;

	UGizmoElementRotateAxis* Element = NewObject<UGizmoElementRotateAxis>();

	FGizmoPerStateValueMaterialVariant GizmoMaterials;
	GizmoMaterials.Default.Emplace(FGizmoMaterialVariant({ }, TransparentVertexColorMaterial));

	FGizmoPerStateValueLinearColor GizmoColors;
	GizmoColors.Default = Style.RotateStyle.ScreenSpaceCircleColor;

	FGizmoElementRotateAxisStyle ElementStyle =
		FTransformGizmoAccessorPrivate::MakeRotateAxisStyle(
			Style,
			GizmoMaterials,
			GizmoColors,
			AxisMaterialScreenSpaceTranslucent,
			TransparentVertexColorMaterial,
			GetSizeCoefficient());

	ElementStyle.Radius = Style.RotateStyle.AxisStyle.Radius + Style.RotateStyle.ScreenSpaceRadiusOffset;
	ElementStyle.LineThicknessMultiplier = Style.LineThicknessMultiplier;
	ElementStyle.DeltaFillHSVModifier = FLinearColor(0.0f, 1.0f, 1.0f);

	Element->Setup(
		static_cast<uint32>(ETransformGizmoPartIdentifier::RotateScreenSpace),
		EAxisList::Screen,
		ElementStyle);

	UpdateRotateScreenSpaceHandle(Element);

	Element->SetGizmoViewContext(GizmoViewContext);
	Element->SetViewAlignType(EGizmoElementViewAlignType::PointEye);
	Element->SetViewAlignNormal(-FVector::ForwardVector);
	Element->SetViewAlignAxis(FVector::UpVector);

	if (IAssetEditorContextInterface* AssetEditorContext = GetGizmoManager()->GetContextObjectStore()->FindContext<IAssetEditorContextInterface>())
	{
		if (IToolkitHost* ToolkitHost = AssetEditorContext->GetMutableToolkitHost())
		{
			Element->SetWidgetHost(ToolkitHost);
		}
	}

	return Element;
}

void UEditorTRSGizmo::UpdateRotateScreenSpaceHandle(UGizmoElementRotateAxis* InElement)
{
	using namespace UE::Editor::InteractiveToolsFramework;
	
	if (!InElement)
	{
		return;
	}

	FGizmoPerStateValueMaterialVariant GizmoMaterials;
	GizmoMaterials.Default.Emplace(FGizmoMaterialVariant({ }, TransparentVertexColorMaterial));

	FGizmoPerStateValueLinearColor GizmoColors;
	GizmoColors.Default = Style.RotateStyle.ScreenSpaceCircleColor;

	FGizmoElementRotateAxisStyle ElementStyle = Private::FTransformGizmoAccessorPrivate::MakeRotateAxisStyle(
		Style,
		GizmoMaterials,
		GizmoColors,
		AxisMaterialScreenSpaceTranslucent,
		TransparentVertexColorMaterial,
		GetSizeCoefficient());

	ElementStyle.Radius = Style.RotateStyle.AxisStyle.Radius + Style.RotateStyle.ScreenSpaceRadiusOffset;
	ElementStyle.LineThicknessMultiplier = Style.LineThicknessMultiplier;
	ElementStyle.DeltaFillHSVModifier = FLinearColor(0.0f, 1.0f, 1.0f);

	InElement->SetStyle(ElementStyle);
	InElement->UpdateElements();

	InElement->SetViewAlignType(EGizmoElementViewAlignType::PointEye);
	InElement->SetViewAlignNormal(-FVector::ForwardVector);
	InElement->SetViewAlignAxis(FVector::UpVector);

	UpdateElement(InElement, Style.RotateStyle.AxisStyle);
}

void UEditorTRSGizmo::UpdateElement(UGizmoElementBase* InElement, const TOptional<FGizmoStyleBase>& InStyle)
{
	if (!ensure(InElement))
	{
		return;
	}

	InElement->SetPixelHitDistanceThreshold(InStyle.IsSet() ? InStyle->PixelHitDistanceThreshold : Style.PixelHitDistanceThreshold);
	InElement->SetMinimumPixelHitDistanceThreshold(InStyle.IsSet() ? InStyle->MinimumPixelHitDistanceThreshold : Style.MinimumPixelHitDistanceThreshold);
}

void UEditorTRSGizmo::UpdateElements()
{
	const FVector XAxis = FVector::XAxisVector;
	const FVector YAxis = FVector::YAxisVector;
	const FVector ZAxis = FVector::ZAxisVector;

	if (GizmoElementRoot)
	{
		GizmoElementRoot->SetHoverMaterial(HoverAxisMaterial);
		GizmoElementRoot->SetInteractMaterial(InteractAxisMaterial);
		GizmoElementRoot->SetSelectMaterial(SelectAxisMaterial);
		GizmoElementRoot->SetSubdueMaterial(SubdueAxisMaterial);

		GizmoElementRoot->SetHoverLineColor(Style.HoverColor);
		GizmoElementRoot->SetHoverVertexColor(Style.HoverColor);
		GizmoElementRoot->SetInteractLineColor(Style.InteractColor);
		GizmoElementRoot->SetInteractVertexColor(Style.InteractColor);
		GizmoElementRoot->SetSelectLineColor(Style.SelectColor);
		GizmoElementRoot->SetSelectVertexColor(Style.SelectColor);
	}

	if (RotateGimbalElement && !RotateGimbalElement->GetSubElements().IsEmpty())
	{
		RotateGimbalElement->SetHoverMaterial(HoverAxisMaterial);
		RotateGimbalElement->SetInteractMaterial(InteractAxisMaterial);
		RotateGimbalElement->SetSelectMaterial(SelectAxisMaterial);
		RotateGimbalElement->SetSubdueMaterial(SubdueAxisMaterial);

		RotateGimbalElement->SetHoverLineColor(Style.HoverColor);
		RotateGimbalElement->SetHoverVertexColor(Style.HoverColor);
		RotateGimbalElement->SetInteractLineColor(Style.InteractColor);
		RotateGimbalElement->SetInteractVertexColor(Style.InteractColor);
		RotateGimbalElement->SetSelectLineColor(Style.SelectColor);
		RotateGimbalElement->SetSelectVertexColor(Style.SelectColor);

		UpdateRotateAxis(RotateGimbalElement->GetAxisElement<UGizmoElementRotateAxis>(EAxis::X), EAxis::X);
		UpdateRotateAxis(RotateGimbalElement->GetAxisElement<UGizmoElementRotateAxis>(EAxis::Y), EAxis::Y);
		UpdateRotateAxis(RotateGimbalElement->GetAxisElement<UGizmoElementRotateAxis>(EAxis::Z), EAxis::Z);
	}

	UpdatePlanarHandle(TranslatePlanarXYElement, XAxis, YAxis);
	UpdatePlanarHandle(TranslatePlanarYZElement, YAxis, ZAxis);
	UpdatePlanarHandle(TranslatePlanarXZElement, XAxis, ZAxis);

	UpdateTranslateScreenSpaceHandle(TranslateScreenSpaceElement);

	UpdateTranslateGroup(TranslateGroupElement);
	UpdateRotateAxisSet(RotateAxisSetElement);
	UpdateScaleGroup(ScaleGroupElement);

	UpdateArcballCircleHandle(RotateArcballElement);
	UpdateRotateScreenSpaceHandle(RotateScreenSpaceElement2);
}

FTransform UEditorTRSGizmo::GetGizmoTransform() const
{
	if (TransformAdjuster.IsValid() && GizmoViewContext)
	{
		return TransformAdjuster->GetAdjustedComponentToWorld(*GizmoViewContext, ActiveTarget ? GetActiveTransform() : CurrentTransform);
	}

	return CurrentTransform;
}

void UEditorTRSGizmo::UpdateMaterials()
{
	const FName GizmoColorParameterName = "GizmoColor";

	auto SetCommonParametersWithColor = [&, GizmoColorParameterName](UMaterialInstanceDynamic* InMaterialInstance, const FLinearColor& InColor)
	{
		using namespace UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals;
		InMaterialInstance->SetVectorParameterValue(GizmoColorParameterName, InColor);
	};

	auto SetCommonParameters = [&](UMaterialInstanceDynamic* InMaterialInstance, const EAxisList::Type InAxis, const float InOpacity = 1.0f)
	{
		using namespace UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals;
		SetCommonParametersWithColor(InMaterialInstance, GetAxisColor(InAxis, Style).CopyWithNewOpacity(InOpacity));
	};

	auto SetShadingParameters = [&](UMaterialInstanceDynamic* InMaterialInstance)
	{
		if (Style.bUseShading)
		{
			InMaterialInstance->SetScalarParameterValue("Ambient", Style.ShadingAmbient);
			InMaterialInstance->SetScalarParameterValue("SpecularGlossiness", Style.ShadingSpecularGlossiness);
		}
	};

	UMaterialInterface* AxisMaterialSolid = GetMaterialPermutation(Style.bUseShading, false, false);
	UMaterialInterface* AxisMaterialTranslucent = GetMaterialPermutation(Style.bUseShading, true, false);

	// We make this assumption based on a single material, where a series of them are based on the same one (that may have changed)
	bool bInstantiateMaterials = AxisMaterialX == nullptr || (AxisMaterialX && AxisMaterialX->GetBaseMaterial() != AxisMaterialSolid);

	// UseShading can be toggled, so recreate the materials if needed
	if (bInstantiateMaterials)
	{
		AxisMaterialX = UMaterialInstanceDynamic::Create(AxisMaterialSolid, nullptr);
		AxisMaterialY = UMaterialInstanceDynamic::Create(AxisMaterialSolid, nullptr);
		AxisMaterialZ = UMaterialInstanceDynamic::Create(AxisMaterialSolid, nullptr);
	}

	SetCommonParameters(AxisMaterialX, EAxisList::X);
	SetCommonParameters(AxisMaterialY, EAxisList::Y);
	SetCommonParameters(AxisMaterialZ, EAxisList::Z);

	SetShadingParameters(AxisMaterialX);
	SetShadingParameters(AxisMaterialY);
	SetShadingParameters(AxisMaterialZ);

	const float AxisOpacity = Style.RotateStyle.AxisStyle.DeltaFillOpacity;
	const float SubduedOpacity = Style.SubdueColor.A;

	if (bInstantiateMaterials)
	{
		AxisMaterialScreenSpaceTranslucent = UMaterialInstanceDynamic::Create(AxisMaterialTranslucent, nullptr);
		
		AxisMaterialXTranslucent = UMaterialInstanceDynamic::Create(AxisMaterialTranslucent, nullptr);
		AxisMaterialYTranslucent = UMaterialInstanceDynamic::Create(AxisMaterialTranslucent, nullptr);
		AxisMaterialZTranslucent = UMaterialInstanceDynamic::Create(AxisMaterialTranslucent, nullptr);

		AxisMaterialXSubdued = UMaterialInstanceDynamic::Create(AxisMaterialTranslucent, nullptr);
		AxisMaterialYSubdued = UMaterialInstanceDynamic::Create(AxisMaterialTranslucent, nullptr);
		AxisMaterialZSubdued = UMaterialInstanceDynamic::Create(AxisMaterialTranslucent, nullptr);
	}

	AxisMaterialScreenSpaceTranslucent->SetVectorParameterValue(GizmoColorParameterName, Style.RotateStyle.ScreenSpaceCircleColor.CopyWithNewOpacity(AxisOpacity));

	SetCommonParameters(AxisMaterialXTranslucent, EAxisList::X, AxisOpacity);
	SetCommonParameters(AxisMaterialYTranslucent, EAxisList::Y, AxisOpacity);
	SetCommonParameters(AxisMaterialZTranslucent, EAxisList::Z, AxisOpacity);

	SetCommonParameters(AxisMaterialXSubdued, EAxisList::X, SubduedOpacity);
	SetCommonParameters(AxisMaterialYSubdued, EAxisList::Y, SubduedOpacity);
	SetCommonParameters(AxisMaterialZSubdued, EAxisList::Z, SubduedOpacity);

	auto CreateMIDIfNeeded = [bInstantiateMaterials](TObjectPtr<UMaterialInstanceDynamic>& InOutMaterialInstance, UMaterialInterface* InBaseMaterial)
	{
		if (!InOutMaterialInstance || bInstantiateMaterials)
		{
			InOutMaterialInstance = UMaterialInstanceDynamic::Create(InBaseMaterial, nullptr);
		}
	};

	CreateMIDIfNeeded(GreyMaterial, AxisMaterialSolid);
	CreateMIDIfNeeded(WhiteMaterial, AxisMaterialSolid);

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	CreateMIDIfNeeded(CurrentAxisMaterial, AxisMaterialSolid);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	CreateMIDIfNeeded(HoverAxisMaterial, AxisMaterialSolid);
	CreateMIDIfNeeded(InteractAxisMaterial, AxisMaterialSolid);
	CreateMIDIfNeeded(SelectAxisMaterial, AxisMaterialSolid);
	CreateMIDIfNeeded(SubdueAxisMaterial, AxisMaterialTranslucent);

	CreateMIDIfNeeded(OpaquePlaneMaterialXY, AxisMaterialSolid);

	SetShadingParameters(GreyMaterial);
	SetShadingParameters(WhiteMaterial);
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	SetShadingParameters(CurrentAxisMaterial);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	SetShadingParameters(OpaquePlaneMaterialXY);

	GreyMaterial->SetVectorParameterValue(GizmoColorParameterName, Style.GreyColor);
	WhiteMaterial->SetVectorParameterValue(GizmoColorParameterName, Style.WhiteColor);
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	CurrentAxisMaterial->SetVectorParameterValue(GizmoColorParameterName, Style.CurrentColor);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	SetCommonParametersWithColor(HoverAxisMaterial, Style.HoverColor);
	SetCommonParametersWithColor(InteractAxisMaterial, Style.InteractColor);
	SetCommonParametersWithColor(SelectAxisMaterial, Style.SelectColor);
	SetCommonParametersWithColor(SubdueAxisMaterial, Style.SubdueColor);

	SetShadingParameters(HoverAxisMaterial);
	SetShadingParameters(InteractAxisMaterial);
	SetShadingParameters(SelectAxisMaterial);
	SetShadingParameters(SubdueAxisMaterial);

	OpaquePlaneMaterialXY->SetVectorParameterValue(GizmoColorParameterName, FLinearColor::White);

	if (!TransparentVertexColorMaterial)
	{
		TransparentVertexColorMaterial = GetMaterialPermutation(false, false, true);
	}
	
	if (!GridMaterial)
	{
		GridMaterial = (UMaterial*)StaticLoadObject(
			UMaterial::StaticClass(), nullptr,
			TEXT("/Engine/EditorMaterials/WidgetGridVertexColorMaterial_Ma.WidgetGridVertexColorMaterial_Ma"), nullptr,
			LOAD_None, nullptr);

		if (!GridMaterial)
		{
			GridMaterial = TransparentVertexColorMaterial;
		}
	}
}

void UEditorTRSGizmo::SetGizmoViewContext(UGizmoViewContext* InGizmoViewContext)
{
	GizmoViewContext = InGizmoViewContext;

	if (TranslateGroupElement)
	{
		TranslateGroupElement->SetGizmoViewContext(GizmoViewContext);
	}

	if (RotateAxisSetElement)
	{
		RotateAxisSetElement->SetGizmoViewContext(GizmoViewContext);
	}

	if (ScaleGroupElement)
	{
		ScaleGroupElement->SetGizmoViewContext(GizmoViewContext);
	}
}

void UEditorTRSGizmo::SetupOnHoverFunctions()
{
	constexpr int32 NumParts = static_cast<int>(ETransformGizmoPartIdentifier::Max);
	HoverElements.SetNum(NumParts);
}

UMaterialInterface* UEditorTRSGizmo::GetMaterialPermutation(const bool bInUseShading, const bool bInTranslucent, const bool bInVertexColored) const
{
	constexpr const TCHAR* BaseMaterialPath_SolidShaded = TEXT("/Engine/EditorMaterials/TransformGizmoMaterial_PseudoLitMasked.TransformGizmoMaterial_PseudoLitMasked");
	constexpr const TCHAR* BaseMaterialPath_SolidUnshaded = TEXT("/Engine/EditorMaterials/TransformGizmoMaterial_UnlitMasked.TransformGizmoMaterial_UnlitMasked");
	constexpr const TCHAR* BaseMaterialPath_UnlitMasked = TEXT("/Engine/EditorMaterials/TransformGizmoMaterial_UnlitMasked.TransformGizmoMaterial_UnlitMasked");
	constexpr const TCHAR* BaseMaterialPath_VertexColor_SolidShaded = TEXT("/Engine/EditorMaterials/TransformGizmoMaterial_VertexColor_PseudoLitMasked.TransformGizmoMaterial_VertexColor_PseudoLitMasked");
	constexpr const TCHAR* BaseMaterialPath_VertexColor_SolidUnshaded = TEXT("/Engine/EditorMaterials/TransformGizmoMaterial_VertexColor_UnlitMasked.TransformGizmoMaterial_VertexColor_UnlitMasked");

	auto GetCustomOrBaseMaterial = [this](const FString& InMaterialName) -> UMaterialInterface*
	{
		if (CustomizationFunction)
		{
			const FGizmoCustomization& GizmoCustomization = CustomizationFunction();
			if (IsValid(GizmoCustomization.Material))
			{
				return GizmoCustomization.Material.Get();
			}
		}

		UMaterialInterface* Material = FindObject<UMaterialInterface>(nullptr, *InMaterialName);
		if (!Material)
		{
			Material = LoadObject<UMaterialInterface>(nullptr, *InMaterialName, nullptr, LOAD_None, nullptr);
		}

		return Material ? Material : GEngine->ArrowMaterial.Get();
	};

	if (bInTranslucent)
	{
		return GetCustomOrBaseMaterial(BaseMaterialPath_UnlitMasked);
	}

	if (bInVertexColored)
	{
		return GetCustomOrBaseMaterial(
			bInUseShading
			? BaseMaterialPath_VertexColor_SolidShaded
			: BaseMaterialPath_VertexColor_SolidUnshaded);
	}

	return GetCustomOrBaseMaterial(
			bInUseShading
			? BaseMaterialPath_SolidShaded
			: BaseMaterialPath_SolidUnshaded);
}

bool UEditorTRSGizmo::CanInteractWithPart(const ETransformGizmoPartIdentifier InPartId) const
{
	bool bCanInteractWithPart = true;

	if (bGimbalRotationMode
		&& InPartId == ETransformGizmoPartIdentifier::RotateArcball)
	{
		// In gimbal mode, we don't allow interaction with the arc ball rotation
		bCanInteractWithPart = false;
	}

	return bCanInteractWithPart;
}

ETransformGizmoPartIdentifier UEditorTRSGizmo::GetHitPartInternal(const FInputDeviceRay& InDeviceRay, FInputRayHit& OutRayHit) const
{
	ETransformGizmoPartIdentifier HitPart = ETransformGizmoPartIdentifier::Default;
	if (IsVisible(EViewportContext::Hovered) && CanInteract() && HitTarget)
	{
		OutRayHit = HitTarget->IsHit(InDeviceRay);
		if (OutRayHit.bHit && VerifyPartIdentifier(OutRayHit.HitIdentifier))
		{
			// Update Debug
			if (GizmoLocals::DoDebugDraw())
			{
				DebugData.LastDeviceRay = InDeviceRay;
				DebugData.LastRayHit = OutRayHit;
			}

			HitPart = static_cast<ETransformGizmoPartIdentifier>(OutRayHit.HitIdentifier);
		}
		else
		{
			HitPart = ETransformGizmoPartIdentifier::Default;
		}
	}

	return HitPart;
}
 
void UEditorTRSGizmo::InitializeInteractionPlane(const EAxisList::Type InAxisList)
{
	using namespace UE::Editor::InteractiveToolsFramework::Private;
	
	// Interaction Plane
	const FVector PlaneOrigin = CurrentTransform.GetLocation();

	FVector PlaneNormal;
	FVector PlaneAxisX; // Up
	FVector PlaneAxisY; // Side

	if (InAxisList == EAxisList::Screen)
	{
		PlaneNormal = -GizmoViewContext->GetViewDirection();
		PlaneAxisX = GizmoViewContext->GetViewUp();
		PlaneAxisY = GizmoViewContext->GetViewRight();
	}
	else
	{
		const EAxisList::Type AxisListForAxisBasis =
			IsAxisPlanar(InAxisList)
			? GetPlaneNormalAxis(InAxisList)
			: InAxisList;

		GetAxisBasis(AxisListForAxisBasis, PlaneNormal, PlaneAxisY, PlaneAxisX);

		PlaneNormal = GetWorldAxis(PlaneNormal);
		PlaneAxisX = GetWorldAxis(PlaneAxisX);
		PlaneAxisY = GetWorldAxis(PlaneAxisY);
	}

	InteractionPlane = UE::Geometry::FFrame3d(PlaneOrigin, PlaneNormal, PlaneAxisX, PlaneAxisY);
	InteractionPlanarOrigin = PlaneOrigin;
	InteractionPlanarNormal = PlaneNormal;
	InteractionPlanarAxisX = PlaneAxisX;
	InteractionPlanarAxisY = PlaneAxisY;
}

void UEditorTRSGizmo::InitializeInteractionPlane(const UE::Geometry::FFrame3d& InFrame)
{
	InteractionPlane = InFrame;
	InteractionPlanarOrigin = InFrame.Origin;
	InteractionPlanarNormal = InFrame.X();
	InteractionPlanarAxisX = InFrame.Y();
	InteractionPlanarAxisY = InFrame.Z();
}

void UEditorTRSGizmo::InitializeScreenInteraction(const FInputDeviceRay& InDeviceRay)
{
	// @todo: remove?
}

void UEditorTRSGizmo::InitializeInteractionSign()
{
	// Only calculate if the direction-to-camera and aligned plane normal are approximately inverse
	if (FVector::DotProduct(-GizmoViewContext->GetViewDirection(), AlignedInteractionPlanarNormal) < 0.0)
	{
		ViewToAlignedSign.X = UE::Editor::GizmoMath::ComputePositivePlaneSignForView(
			GizmoViewContext,
			AlignedInteractionPlane,
			ViewToAlignedSign.X);
	}
	else // Otherwise reset
	{
		ViewToAlignedSign = FVector::OneVector;
	}

	UE_LOG(LogTransformGizmo, Verbose,
		TEXT("InteractionToAlignedSign: %s"),
		*ViewToAlignedSign.ToString());
}

void UEditorTRSGizmo::ApplyStyle()
{
	if (DirectionalCursorWidget.IsValid())
	{
		float CursorSize = Style.CursorSize;
		if (Style.bUsePlatformCursorSize)
		{
			CursorSize = FSlateApplication::Get().GetCursorSize().GetMax();
		}

		DirectionalCursorWidget->SetSize(FVector2f(CursorSize, CursorSize));
	}

	UpdateElements();
}

EAxis::Type UEditorTRSGizmo::GetAxisForIndex(const int32 InIndex) const
{
	if (!ensure(InIndex != INDEX_NONE && InIndex < 3))
	{
		return EAxis::None;
	}

	static TArray<EAxis::Type> Axis = { EAxis::X, EAxis::Y, EAxis::Z };
	return Axis[InIndex];
}

EAxis::Type UEditorTRSGizmo::GetAxisForPart(const ETransformGizmoPartIdentifier InPartId) const
{
	int32 AxisIndex = INDEX_NONE;

	if (InPartId >= ETransformGizmoPartIdentifier::TranslateAll && InPartId <= ETransformGizmoPartIdentifier::TranslateScreenSpace)
	{
		AxisIndex = GetTranslateAxisIndexForPart(InPartId);
	}
	else if (InPartId >= ETransformGizmoPartIdentifier::RotateAll && InPartId <= ETransformGizmoPartIdentifier::RotateZGimbal)
	{
		AxisIndex = GetRotateAxisIndexForPart(InPartId);
	}
	else if (InPartId >= ETransformGizmoPartIdentifier::ScaleAll && InPartId <= ETransformGizmoPartIdentifier::ScaleUniform)
	{
		AxisIndex = GetScaleAxisIndexForPart(InPartId);
	}

	if (!ensure(AxisIndex != INDEX_NONE))
	{
		return EAxis::None;
	}

	return GetAxisForIndex(AxisIndex);
}

EAxisList::Type UEditorTRSGizmo::GetAxisListForPart(const ETransformGizmoPartIdentifier InPartId) const
{
	const EAxis::Type Axis = GetAxisForPart(InPartId);
	if (!ensure(Axis != EAxis::None))
	{
		return EAxisList::None;
	}

	return EAxisList::FromAxis(Axis, AxisDisplayInfo::GetAxisDisplayCoordinateSystem());
}

FVector UEditorTRSGizmo::GetAxisVectorForPart(const ETransformGizmoPartIdentifier InPartId) const
{
	const int32 RotateID = GetRotateAxisIndexForPart(InPartId);
	if (!ensure(RotateID != INDEX_NONE))
	{
		return FVector::ZeroVector;
	}

	static const TArray<FVector> RotateAxis({ FVector::XAxisVector, FVector::YAxisVector, -FVector::ZAxisVector });
	return GetWorldAxis(RotateAxis[RotateID]);
}

int32 UEditorTRSGizmo::GetTranslateAxisIndexForPart(const ETransformGizmoPartIdentifier InPartId)
{
	static const TArray TranslateIDs({
		ETransformGizmoPartIdentifier::TranslateXAxis,
		ETransformGizmoPartIdentifier::TranslateYAxis,
		ETransformGizmoPartIdentifier::TranslateZAxis
	});

	return TranslateIDs.IndexOfByKey(InPartId);
}

void UEditorTRSGizmo::BeginTranslateDelta() const
{
	if (!TranslateGroupElement)
	{
		return;
	}

	UGizmoElementTranslateGroup::FDeltaParameters DeltaParameters;
	DeltaParameters.Transform = CurrentTransform;
	DeltaParameters.TransformLocation2D = InteractionScreenObjectPos2D;
	DeltaParameters.AxisList = InteractionAxisList.GetValue() == EAxisList::Screen ? EAxisList::XYZ : InteractionAxisList.GetValue();
	DeltaParameters.bIsIndirectInteraction = bIndirectManipulation;
	DeltaParameters.PlaneNormal = InteractionPlanarNormal;
	DeltaParameters.CoordinateSystem = GetCoordinateSystem();
	
	TranslateGroupElement->BeginDelta(DeltaParameters);
}

void UEditorTRSGizmo::UpdateTranslateDelta() const
{
	if (!TranslateGroupElement)
	{
		return;
	}

	UGizmoElementTranslateGroup::FDeltaParameters DeltaParameters;
	DeltaParameters.Transform = GetActiveTransform();
	DeltaParameters.TransformLocation2D = InteractionScreenCurrPos;
	DeltaParameters.AxisList = InteractionAxisList.GetValue() == EAxisList::Screen ? EAxisList::XYZ : InteractionAxisList.GetValue();
	DeltaParameters.bIsIndirectInteraction = bIndirectManipulation;
	DeltaParameters.PlaneNormal = InteractionPlanarNormal;
	DeltaParameters.CoordinateSystem = GetCoordinateSystem();
	
	TranslateGroupElement->UpdateDelta(DeltaParameters);
}

void UEditorTRSGizmo::SetRotateMode(const TEnumAsByte<EAxisRotateMode::Type> InRotateMode)
{
	RotateMode = InRotateMode;

	// Update Debug
	if (GizmoLocals::DoDebugDraw())
	{
		FString RotateModeString;

		switch (RotateMode)
		{
		case EAxisRotateMode::Pull:
			RotateModeString = TEXT("Pull");
			break;

		case EAxisRotateMode::Arc:
			RotateModeString = TEXT("Arc");
			break;

		case EAxisRotateMode::ScreenArc:
			RotateModeString = TEXT("ScreenArc");
			break;

		default:
			RotateModeString = TEXT("(Invalid)");
			break;
		}

		DebugData.DebugString = TEXT("Rotate Mode: ") + RotateModeString;
	}
}

template <typename MakePullQuatFunc, typename MakeArcQuatFunc>
void UEditorTRSGizmo::OnClickDragRotateAxisInternal(
	const FInputDeviceRay& InDragPos,
	UGizmoElementRotateAxis* InElement,
	MakePullQuatFunc&& InMakePullQuat,
	MakeArcQuatFunc&& InMakeArcQuat)
{
	// Always perform ray/plane intersection
	bool bHitPlane = false;
	FVector::FReal HitDepth;
	FVector HitPoint = FVector::ZeroVector;
	if (GetRayParamIntersectionWithInteractionPlane(InDragPos, HitDepth))
	{
		HitPoint = InDragPos.WorldRay.Origin + InDragPos.WorldRay.Direction * HitDepth;
		InteractionPlanarCurrPoint = HitPoint;
		bHitPlane = true;
	}

	const double PreviousAngle = InteractionCurrAngle;
	const FVector2D PreviousScreenPos = InteractionScreenCurrPos;
	const EAxis::Type Axis = EAxis::FromAxisList(InteractionAxisList.GetValue());

	// For single axis, we just store the sign in X - no need to get the corresponding element. Ignore sign for Arc mode, where no screen->world conversion is needed.
	const double AngleSign = RotateMode == EAxisRotateMode::Arc
		? 1.0
		: RotateMode == EAxisRotateMode::Pull
			? (Axis == EAxis::Z ? -1.0 : 1.0) * ViewToAlignedSign.X
			: ViewToAlignedSign.X;

	switch (RotateMode)
	{
	case EAxisRotateMode::Pull:
	{
		double Angle = PreviousAngle;
		double DeltaAngle = FMath::DegreesToRadians(ComputeAxisRotateDeltaAngle(PreviousScreenPos, InDragPos));
		Angle += DeltaAngle;

		// Correct to avoid wrapping etc.
		Angle = PreviousAngle + FMath::FindDeltaAngleRadians(FMath::UnwindRadians(PreviousAngle), Angle);

		DeltaAngle = FMath::FindDeltaAngleRadians(PreviousAngle, Angle);
		SnapRotateAngleDelta(DeltaAngle, InteractionAxisList);

		// Reapply the (potentially) snapped delta angle
		Angle = PreviousAngle + DeltaAngle;

		const FQuat Delta = std::forward<MakePullQuatFunc>(InMakePullQuat)(DeltaAngle, AngleSign, PreviousScreenPos, InDragPos.ScreenPosition);
		ApplyRotateDelta(Delta);

		if (UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::bLogRotation)
		{
			UE_LOG(LogTransformGizmo, Verbose, TEXT("AngleSign: %.1f"), AngleSign);
		}

		InteractionDelta.X += DeltaAngle;
		InteractionCurrAngle = Angle;
		InteractionScreenCurrPos = FMath::IsNearlyZero(DeltaAngle) ? PreviousScreenPos : InDragPos.ScreenPosition;

		// Update Debug
		if (GizmoLocals::DoDebugDraw())
		{
			DebugData.InteractionCurrent.SetLocation(HitPoint);

			const double HitAngle = InteractionCurrAngle + DeltaAngle;
			DebugData.InteractionAngleCurrent += FMath::FindDeltaAngleRadians(DebugData.InteractionAngleCurrent, HitAngle);
			DebugData.InteractionRadius = FVector::Distance(DebugData.TransformStart.GetLocation(), DebugData.InteractionCurrent.GetLocation());
			DebugData.InteractionPlaneNormal = Delta.GetRotationAxis();
		}

		break;
	}
	case EAxisRotateMode::Arc:
	case EAxisRotateMode::ScreenArc:
	{
		if (bHitPlane)
		{
			double HitAngle = GizmoMath::ComputeAngleInPlane(
				HitPoint,
				InteractionPlanarOrigin,
				InteractionPlanarNormal,
				InteractionPlanarAxisX,
				InteractionPlanarAxisY);

			InteractionScreenCurrPos = InDragPos.ScreenPosition;

			const FVector2D HitCoord = GizmoMath::ComputeCoordinatesInPlane(
				HitPoint,
				InteractionPlanarOrigin,
				InteractionPlanarNormal,
		InteractionPlanarAxisX,
		InteractionPlanarAxisY);

			InteractionPlanarCurrPoint2D = HitCoord;

			// Correct to avoid wrapping etc.
			HitAngle = PreviousAngle + FMath::FindDeltaAngleRadians(FMath::UnwindRadians(PreviousAngle), HitAngle);

			double HitAngleDelta = FMath::FindDeltaAngleRadians(PreviousAngle, HitAngle);
			SnapRotateAngleDelta(HitAngleDelta, InteractionAxisList);

			// Reapply the (potentially) snapped delta angle
			HitAngle = PreviousAngle + HitAngleDelta;

			const FQuat Delta = std::forward<MakeArcQuatFunc>(InMakeArcQuat)(HitAngleDelta, AngleSign);
			ApplyRotateDelta(Delta);

			InteractionDelta.X += (HitAngleDelta * AngleSign);
			InteractionCurrAngle = HitAngle;

			// Update Debug
			if (GizmoLocals::DoDebugDraw())
			{
				DebugData.InteractionCurrent.SetLocation(HitPoint);
				DebugData.InteractionRadius = FVector::Distance(DebugData.TransformStart.GetLocation(), DebugData.InteractionCurrent.GetLocation());
				DebugData.InteractionPlaneNormal = InteractionPlanarNormal;
			}
		}
		break;
	}
	default:
		ensure(false);
		break;
	}

	if (GizmoLocals::DoDebugDraw())
	{
		UE::Editor::GizmoMath::ComputeAngleInPlaneFromScreen(
			GizmoViewContext,
			InteractionScreenCurrPos,
			AlignedInteractionPlane,
			DebugData.Test,
			DebugData.InteractionAngleCurrent);
		
		UE::Editor::GizmoMath::ComputePointOnCircleFromScreen(
			GizmoViewContext,
			InteractionScreenCurrPos,
			200.0,
			AlignedInteractionPlane,
			DebugData.Test3);
	}

	// Update element deltas
	if (ensure(InElement))
	{
		UpdateRotateAxisDelta(InElement);	
	}
}

int32 UEditorTRSGizmo::GetRotateAxisIndexForPart(const ETransformGizmoPartIdentifier InPartId)
{
	// Accounts for both regular and gimbal
	static const TArray RotateIDs({
		ETransformGizmoPartIdentifier::RotateXAxis,
		ETransformGizmoPartIdentifier::RotateYAxis,
		ETransformGizmoPartIdentifier::RotateZAxis,

		ETransformGizmoPartIdentifier::RotateXGimbal,
		ETransformGizmoPartIdentifier::RotateYGimbal,
		ETransformGizmoPartIdentifier::RotateZGimbal
	});

	return RotateIDs.IndexOfByKey(InPartId) % 3;
}

void UEditorTRSGizmo::BeginRotateAxisDelta(UGizmoElementRotateAxis* InElement) const
{
	if (!InElement)
	{
		return;
	}

	UGizmoElementRotateAxis::FDeltaParameters DeltaParameters;
	DeltaParameters.bIsIndirectManipulation = bIndirectManipulation;
	DeltaParameters.Transform = CurrentTransform;
	DeltaParameters.RotationContext = GetRotationContext();
	DeltaParameters.Angle = InteractionStartAngle - AlignedInteractionAngleOffset;
	DeltaParameters.PlaneNormal = InteractionPlanarNormal;
	DeltaParameters.CoordinateSystem = GetCoordinateSystem();
	DeltaParameters.CursorLocation = InteractionPlanarStartPoint;
	DeltaParameters.CursorLocation2D = InteractionPlanarStartPoint2D;
	DeltaParameters.RotateMode = RotateMode;

	InElement->BeginDelta(DeltaParameters);
}

void UEditorTRSGizmo::UpdateRotateAxisDelta(UGizmoElementRotateAxis* InElement) const
{
	if (!InElement)
	{
		return;
	}

	UGizmoElementRotateAxis::FDeltaParameters DeltaParameters;
	DeltaParameters.bIsIndirectManipulation = bIndirectManipulation;
	DeltaParameters.Transform = GetActiveTransform();
	DeltaParameters.Angle = (InteractionStartAngle + InteractionDelta.X) - AlignedInteractionAngleOffset;
	DeltaParameters.CursorLocation = InteractionPlanarCurrPoint;
	DeltaParameters.CursorLocation2D = InteractionPlanarCurrPoint2D;

	constexpr bool bLogRotation = UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::bLogRotation;
	UE_CLOG(bLogRotation, LogTransformGizmo, Verbose, TEXT("InteractionDelta: %.1f"), FMath::RadiansToDegrees(InteractionDelta.X));	

	InElement->UpdateDelta(DeltaParameters);
}

int32 UEditorTRSGizmo::GetScaleAxisIndexForPart(const ETransformGizmoPartIdentifier InPartId)
{
	static const TArray ScaleIDs({
		ETransformGizmoPartIdentifier::ScaleXAxis,
		ETransformGizmoPartIdentifier::ScaleYAxis,
		ETransformGizmoPartIdentifier::ScaleZAxis
	});

	return ScaleIDs.IndexOfByKey(InPartId);
}

double UEditorTRSGizmo::GetScreenSign(const FVector2D& InScreenPosition)
{
	return GetScreenSign(InScreenPosition, InteractionScreenObjectPos2D);
}

double UEditorTRSGizmo::GetScreenSign(const FVector2D& InScreenPosition, const FVector2D& InSignAxisOrigin)
{
	return FMath::Sign(-FVector2D::DotProduct((InSignAxisOrigin - InScreenPosition).GetSafeNormal(), InteractionScreenAxisDirection));
}

void UEditorTRSGizmo::BeginScaleDelta() const
{
	if (!ScaleGroupElement)
	{
		return;
	}

	UGizmoElementScaleGroup::FDeltaParameters DeltaParameters;
	DeltaParameters.Transform = CurrentTransform;
	DeltaParameters.TransformLocation2D = InteractionScreenObjectPos2D;
	DeltaParameters.DeltaScale = InteractionDelta;
	DeltaParameters.AxisList = InteractionAxisList.GetValue() == EAxisList::Screen ? EAxisList::XYZ : InteractionAxisList.GetValue();
	DeltaParameters.bIsIndirectInteraction = bIndirectManipulation;
	DeltaParameters.PlaneNormal = InteractionPlanarNormal;
	DeltaParameters.CoordinateSystem = GetCoordinateSystem();
	DeltaParameters.PlaneIntersectionPoint = InteractionPlanarCurrPoint;
	
	ScaleGroupElement->BeginDelta(DeltaParameters);
}

void UEditorTRSGizmo::UpdateScaleDelta() const
{
	UpdateScaleDelta(InteractionDelta * InteractionDeltaDivisor);
}

void UEditorTRSGizmo::UpdateScaleDelta(const FVector& InDeltaScale) const
{
	if (!ScaleGroupElement)
	{
		return;
	}

	UGizmoElementScaleGroup::FDeltaParameters DeltaParameters;
	DeltaParameters.Transform = GetActiveTransform();
	DeltaParameters.TransformLocation2D = InteractionScreenObjectPos2D;
	DeltaParameters.DeltaScale = InDeltaScale;
	DeltaParameters.AxisList = InteractionAxisList.GetValue() == EAxisList::Screen ? EAxisList::XYZ : InteractionAxisList.GetValue();
	DeltaParameters.bIsIndirectInteraction = bIndirectManipulation;
	DeltaParameters.PlaneNormal = InteractionPlanarNormal;
	DeltaParameters.CoordinateSystem = GetCoordinateSystem();
	DeltaParameters.PlaneIntersectionPoint = InteractionPlanarCurrPoint;
	
	ScaleGroupElement->UpdateDelta(DeltaParameters);
}

void UEditorTRSGizmo::SetupOnClickFunctions()
{
	constexpr int32 NumParts = static_cast<int>(ETransformGizmoPartIdentifier::Max);
	ClickDragElements.Init(nullptr, NumParts);
	OnClickPressFunctions.Init(nullptr, NumParts);
	OnClickDragFunctions.Init(nullptr, NumParts);
	OnClickReleaseFunctions.Init(nullptr, NumParts);

	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateXAxis)] = { &UEditorTRSGizmo::OnClickPressTranslateXAxis };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateYAxis)] = { &UEditorTRSGizmo::OnClickPressTranslateYAxis };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateZAxis)] = { &UEditorTRSGizmo::OnClickPressTranslateZAxis };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateXYPlanar)] = { &UEditorTRSGizmo::OnClickPressTranslateXYPlanar };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateYZPlanar)] = { &UEditorTRSGizmo::OnClickPressTranslateYZPlanar };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateXZPlanar)] = { &UEditorTRSGizmo::OnClickPressTranslateXZPlanar };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateScreenSpace)] = { &UEditorTRSGizmo::OnClickPressScreenSpaceTranslate };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleXAxis)] = { &UEditorTRSGizmo::OnClickPressScaleXAxis };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleYAxis)] = { &UEditorTRSGizmo::OnClickPressScaleYAxis };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleZAxis)] = { &UEditorTRSGizmo::OnClickPressScaleZAxis };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleXYPlanar)] = { &UEditorTRSGizmo::OnClickPressScaleXYPlanar };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleYZPlanar)] = { &UEditorTRSGizmo::OnClickPressScaleYZPlanar };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleXZPlanar)] = { &UEditorTRSGizmo::OnClickPressScaleXZPlanar };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleUniform)] = { &UEditorTRSGizmo::OnClickPressScaleXYZ };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateXAxis)] = { &UEditorTRSGizmo::OnClickPressRotateXAxis };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateYAxis)] = { &UEditorTRSGizmo::OnClickPressRotateYAxis };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateZAxis)] = { &UEditorTRSGizmo::OnClickPressRotateZAxis };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateScreenSpace)] = { &UEditorTRSGizmo::OnClickPressScreenSpaceRotate };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateArcball)] = { &UEditorTRSGizmo::OnClickPressArcBallRotate };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateXGimbal)] = { &UEditorTRSGizmo::OnClickPressGimbalRotateAxis };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateYGimbal)] = { &UEditorTRSGizmo::OnClickPressGimbalRotateAxis };
	OnClickPressFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateZGimbal)] = { &UEditorTRSGizmo::OnClickPressGimbalRotateAxis };

	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateXAxis)] = { &UEditorTRSGizmo::OnClickDragTranslateAxis };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateYAxis)] = { &UEditorTRSGizmo::OnClickDragTranslateAxis };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateZAxis)] = { &UEditorTRSGizmo::OnClickDragTranslateAxis };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateXYPlanar)] = { &UEditorTRSGizmo::OnClickDragTranslatePlanar };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateYZPlanar)] = { &UEditorTRSGizmo::OnClickDragTranslatePlanar };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateXZPlanar)] = { &UEditorTRSGizmo::OnClickDragTranslatePlanar };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateScreenSpace)] = { &UEditorTRSGizmo::OnClickDragScreenSpaceTranslate };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleXAxis)] = { &UEditorTRSGizmo::OnClickDragScaleAxis };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleYAxis)] = { &UEditorTRSGizmo::OnClickDragScaleAxis };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleZAxis)] = { &UEditorTRSGizmo::OnClickDragScaleAxis };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleXYPlanar)] = { &UEditorTRSGizmo::OnClickDragScalePlanar };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleYZPlanar)] = { &UEditorTRSGizmo::OnClickDragScalePlanar };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleXZPlanar)] = { &UEditorTRSGizmo::OnClickDragScalePlanar };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleUniform)] = { &UEditorTRSGizmo::OnClickDragScaleXYZ };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateXAxis)] = { &UEditorTRSGizmo::OnClickDragRotateAxis };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateYAxis)] = { &UEditorTRSGizmo::OnClickDragRotateAxis };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateZAxis)] = { &UEditorTRSGizmo::OnClickDragRotateAxis };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateScreenSpace)] = { &UEditorTRSGizmo::OnClickDragScreenSpaceRotate };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateArcball)] = { &UEditorTRSGizmo::OnClickDragArcBallRotate };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateXGimbal)] = { &UEditorTRSGizmo::OnClickDragGimbalRotateAxis };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateYGimbal)] = { &UEditorTRSGizmo::OnClickDragGimbalRotateAxis };
	OnClickDragFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateZGimbal)] = { &UEditorTRSGizmo::OnClickDragGimbalRotateAxis };

	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateXAxis)] = { &UEditorTRSGizmo::OnClickReleaseTranslateAxis };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateYAxis)] = { &UEditorTRSGizmo::OnClickReleaseTranslateAxis };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateZAxis)] = { &UEditorTRSGizmo::OnClickReleaseTranslateAxis };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateXYPlanar)] = { &UEditorTRSGizmo::OnClickReleaseTranslatePlanar };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateYZPlanar)] = { &UEditorTRSGizmo::OnClickReleaseTranslatePlanar };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateXZPlanar)] = { &UEditorTRSGizmo::OnClickReleaseTranslatePlanar };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::TranslateScreenSpace)] = { &UEditorTRSGizmo::OnClickReleaseScreenSpaceTranslate };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleXAxis)] = { &UEditorTRSGizmo::OnClickReleaseScaleAxis };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleYAxis)] = { &UEditorTRSGizmo::OnClickReleaseScaleAxis };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleZAxis)] = { &UEditorTRSGizmo::OnClickReleaseScaleAxis };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleXYPlanar)] = { &UEditorTRSGizmo::OnClickReleaseScalePlanar };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleYZPlanar)] = { &UEditorTRSGizmo::OnClickReleaseScalePlanar };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleXZPlanar)] = { &UEditorTRSGizmo::OnClickReleaseScalePlanar };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::ScaleUniform)] = { &UEditorTRSGizmo::OnClickReleaseScaleXYZ };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateXAxis)] = { &UEditorTRSGizmo::OnClickReleaseRotateAxis };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateYAxis)] = { &UEditorTRSGizmo::OnClickReleaseRotateAxis };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateZAxis)] = { &UEditorTRSGizmo::OnClickReleaseRotateAxis };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateScreenSpace)] = { &UEditorTRSGizmo::OnClickReleaseScreenSpaceRotate };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateArcball)] = { &UEditorTRSGizmo::OnClickReleaseArcBallRotate };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateXGimbal)] = { &UEditorTRSGizmo::OnClickReleaseRotateAxis };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateYGimbal)] = { &UEditorTRSGizmo::OnClickReleaseRotateAxis };
	OnClickReleaseFunctions[static_cast<int>(ETransformGizmoPartIdentifier::RotateZGimbal)] = { &UEditorTRSGizmo::OnClickReleaseRotateAxis };
}

bool UEditorTRSGizmo::GetRayParamIntersectionWithInteractionPlane(const FInputDeviceRay& InRay, FVector::FReal& OutHitParam)
{
	return GetRayParamIntersectionWithPlane(InRay.WorldRay, InteractionPlanarOrigin, InteractionPlanarNormal, OutHitParam);
}

bool UEditorTRSGizmo::GetRayParamIntersectionWithPlane(const FRay& InRay, const FVector& InPlaneOrigin, const FVector& InPlaneNormal, FVector::FReal& OutHitParam)
{
	// if ray is parallel to plane, nothing has been hit
	if (FMath::IsNearlyZero(FVector::DotProduct(InPlaneNormal, InRay.Direction)))
	{
		return false;
	}

	FPlane Plane(InPlaneOrigin, InPlaneNormal);
	OutHitParam = FMath::RayPlaneIntersectionParam(InRay.Origin, InRay.Direction, Plane);
	if (OutHitParam < 0)
	{
		return false;
	}

	return true;
}

void UEditorTRSGizmo::UpdateHoverState(const bool bInHover, const ETransformGizmoPartIdentifier InHitPartId)
{
	if (GizmoLocals::DoDebugDraw()
		&& GetDefault<UEditorTRSSettings>()->Debug.bFreezeDelta)
	{
		return;
	}
	
	using namespace UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals;
	LogStateChanged("UpdateHoverState", bInHover);

	HitTarget->UpdateHoverState(bInHover, static_cast<uint32>(InHitPartId));
}

void UEditorTRSGizmo::UpdateInteractingState(const bool bInInteracting, const ETransformGizmoPartIdentifier InHitPartId, const bool bIdOnly)
{
	if (!bInInteracting
		&& GizmoLocals::DoDebugDraw()
		&& GetDefault<UEditorTRSSettings>()->Debug.bFreezeDelta)
	{
		return;
	}

	using namespace UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals;
	LogStateChanged("UpdateInteractingState", bInInteracting);

	HitTarget->UpdateInteractingState(bInInteracting, static_cast<uint32>(InHitPartId));

	if (!bIdOnly)
	{
		// Hide
		if (FGizmoElementInteraction::FPartSet* PartsToHide = GizmoElementInteraction.HideOnInteractParts.Find(InHitPartId))
		{
			PartsToHide->ForEachPart([&](const ETransformGizmoPartIdentifier& PartId)
			{
				GizmoElementRoot->UpdatePartVisibleState(!bInInteracting, static_cast<uint32>(PartId));
			});
		}

		// Interact
		if (FGizmoElementInteraction::FPartSet* OtherPartsToInteract = GizmoElementInteraction.InteractGroupParts.Find(InHitPartId))
		{
			OtherPartsToInteract->ForEachPart([&](const ETransformGizmoPartIdentifier& PartId)
			{
				UpdateInteractingState(bInInteracting, PartId, true);
			});
		}
 
		// Subdue
		if (FGizmoElementInteraction::FPartSet* PartsToSubdue = GizmoElementInteraction.SubdueOnInteractParts.Find(InHitPartId))
        {
			PartsToSubdue->ForEachPart([&](const ETransformGizmoPartIdentifier& PartId)
			{
				UpdateSubdueState(bInInteracting, PartId, true);
			});
        }
	}
}

void UEditorTRSGizmo::ResetInteractingStates(const EGizmoTransformMode InMode)
{
	if constexpr (UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::bLogStateChanges)
	{
		UE_LOG(LogTransformGizmo, Verbose, TEXT("ResetInteractingStates"));
	}

	ETransformGizmoPartIdentifier IdBegin = ETransformGizmoPartIdentifier::Default;
	ETransformGizmoPartIdentifier IdEnd = ETransformGizmoPartIdentifier::Max;
	bool bIdOnly = true;

	switch (InMode)
	{
	case EGizmoTransformMode::Translate:
		IdBegin = ETransformGizmoPartIdentifier::TranslateAll;
		IdEnd = ETransformGizmoPartIdentifier::RotateAll;
		break;
	case EGizmoTransformMode::Rotate:
		IdBegin = ETransformGizmoPartIdentifier::RotateAll;
		IdEnd = ETransformGizmoPartIdentifier::ScaleAll;
		break;
	case EGizmoTransformMode::Scale:
		IdBegin = ETransformGizmoPartIdentifier::ScaleAll;
		IdEnd = ETransformGizmoPartIdentifier::Max;
		bIdOnly = false; 
		break;
	default:
		break;
	}

	static constexpr bool bInInteracting = false;
	for (uint32 Id = static_cast<uint32>(IdBegin); Id < static_cast<uint32>(IdEnd); ++Id)
	{
		UpdateInteractingState(bInInteracting, static_cast<ETransformGizmoPartIdentifier>(Id), bIdOnly);

		// Also, reverse any visibility toggles
		if (FGizmoElementInteraction::FPartSet* PartsToHide = GizmoElementInteraction.HideOnInteractParts.Find(static_cast<ETransformGizmoPartIdentifier>(Id)))
		{
			PartsToHide->ForEachPart([&](const ETransformGizmoPartIdentifier& PartId)
			{
				GizmoElementRoot->UpdatePartVisibleState(!bInInteracting, static_cast<uint32>(PartId));
			});
		}
	}
}

void UEditorTRSGizmo::UpdateSelectedState(const bool bInSelected, const ETransformGizmoPartIdentifier InPartId, const bool bIdOnly)
{
	if (!Interaction.bPersistHandleSelection)
	{
		// Bypass if handle selection persistence is disabled
		return;
	}
	
	using namespace UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals;
	LogStateChanged("UpdateSelectedState", bInSelected);

	HitTarget->UpdateSelectedState(bInSelected, static_cast<uint32>(InPartId));
}

void UEditorTRSGizmo::ResetSelectedStates(const EGizmoTransformMode InMode)
{
	if constexpr (UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::bLogStateChanges)
	{
		UE_LOG(LogTransformGizmo, Verbose, TEXT("ResetSelectedStates"));
	}

	if (GizmoLocals::DoDebugDraw()
		&& GetDefault<UEditorTRSSettings>()->Debug.bFreezeDelta)
	{
		return;
	}

	ETransformGizmoPartIdentifier IdBegin = ETransformGizmoPartIdentifier::Default;
	ETransformGizmoPartIdentifier IdEnd = ETransformGizmoPartIdentifier::Max;
	bool bIdOnly = true;

	switch (InMode)
	{
	case EGizmoTransformMode::Translate:
		IdBegin = ETransformGizmoPartIdentifier::TranslateAll;
		IdEnd = ETransformGizmoPartIdentifier::RotateAll;
		break;
	case EGizmoTransformMode::Rotate:
		IdBegin = ETransformGizmoPartIdentifier::RotateAll;
		IdEnd = ETransformGizmoPartIdentifier::ScaleAll;
		break;
	case EGizmoTransformMode::Scale:
		IdBegin = ETransformGizmoPartIdentifier::ScaleAll;
		IdEnd = ETransformGizmoPartIdentifier::Max;
		bIdOnly = false; 
		break;
	default:
		break;
	}

	constexpr bool bSelected = false;
	for (uint32 Id = static_cast<uint32>(IdBegin); Id < static_cast<uint32>(IdEnd); ++Id)
	{
		UpdateSelectedState(bSelected, static_cast<ETransformGizmoPartIdentifier>(Id), bIdOnly);
	}
}

void UEditorTRSGizmo::UpdateSubdueState(const bool bInSubdued, const ETransformGizmoPartIdentifier InPartId, const bool bIdOnly)
{
	using namespace UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals;
	LogStateChanged("UpdateSubdueState", bInSubdued);

	HitTarget->UpdateSubdueState(bInSubdued, static_cast<uint32>(InPartId));
}

void UEditorTRSGizmo::ResetSubdueStates(const EGizmoTransformMode InMode)
{
	if constexpr (UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::bLogStateChanges)
	{
		UE_LOG(LogTransformGizmo, Verbose, TEXT("ResetSubdueStates"));
	}

	ETransformGizmoPartIdentifier IdBegin = ETransformGizmoPartIdentifier::Default;
	ETransformGizmoPartIdentifier IdEnd = ETransformGizmoPartIdentifier::Max;
	bool bIdOnly = true;

	switch (InMode)
	{
	case EGizmoTransformMode::Translate:
		IdBegin = ETransformGizmoPartIdentifier::TranslateAll;
		IdEnd = ETransformGizmoPartIdentifier::RotateAll;
		break;
	case EGizmoTransformMode::Rotate:
		IdBegin = ETransformGizmoPartIdentifier::RotateAll;
		IdEnd = ETransformGizmoPartIdentifier::ScaleAll;
		break;
	case EGizmoTransformMode::Scale:
		IdBegin = ETransformGizmoPartIdentifier::ScaleAll;
		IdEnd = ETransformGizmoPartIdentifier::Max;
		bIdOnly = false; 
		break;
	default:
		break;
	}

	constexpr bool bSubdued = false;
	for (uint32 Id = static_cast<uint32>(IdBegin); Id < static_cast<uint32>(IdEnd); ++Id)
	{
		UpdateSubdueState(bSubdued, static_cast<ETransformGizmoPartIdentifier>(Id), bIdOnly);
	}
}

void UEditorTRSGizmo::EndDeltas()
{
	if (!GizmoLocals::DoDebugDraw()
		|| !GetDefault<UEditorTRSSettings>()->Debug.bFreezeDelta)
	{
		if (TranslateGroupElement)
		{
			TranslateGroupElement->EndDelta();
		}

		if (RotateAxisSetElement)
		{
			RotateAxisSetElement->GetAxisElement(EAxis::X)->EndDelta();
			RotateAxisSetElement->GetAxisElement(EAxis::Y)->EndDelta();
			RotateAxisSetElement->GetAxisElement(EAxis::Z)->EndDelta();
		}

		if (RotateGimbalElement && !RotateGimbalElement->GetSubElements().IsEmpty())
		{
			RotateGimbalElement->GetAxisElement<UGizmoElementRotateAxis>(EAxis::X)->EndDelta();
			RotateGimbalElement->GetAxisElement<UGizmoElementRotateAxis>(EAxis::Y)->EndDelta();
			RotateGimbalElement->GetAxisElement<UGizmoElementRotateAxis>(EAxis::Z)->EndDelta();
		}

		if (ScaleGroupElement)
		{
			ScaleGroupElement->EndDelta();
		}
	}
}

void UEditorTRSGizmo::OnClickPress(const FInputDeviceRay& PressPos)
{
	UE_LOG(LogTransformGizmo, Verbose, TEXT("[%lli] OnClickPress"), GFrameCounter);

	PendingDragFunction.Reset();

	check(OnClickPressFunctions.Num() == static_cast<int>(ETransformGizmoPartIdentifier::Max));

	const ETransformGizmoPartIdentifier ModeLastHitPart = GetCurrentModeLastHitPart();

	if (OnClickPressFunctions[static_cast<int>(LastHitPart)])
	{
		Invoke(OnClickPressFunctions[static_cast<int>(LastHitPart)], this, PressPos);
	}

	if (bInInteraction)
	{
		if (HitTarget && LastHitPart != ETransformGizmoPartIdentifier::Default)
		{
			using namespace UE::Editor::InteractiveToolsFramework::Private;

			ResetSelectedStates(CurrentMode);

			if (LastHitPart != ModeLastHitPart)
			{
				// Clear previously interacting part
				UpdateInteractingState(false, ModeLastHitPart, true);
			}

			UpdateInteractingState(true, LastHitPart);
		}

		BeginTransformEditSequence();

		UpdateCursor(EGizmoElementInteractionState::Interacting, LastHitPart, false);

		// Ensure any new cursor has the correct rotation before displaying
		UpdateCursorRotation(PressPos);
	}
}

void UEditorTRSGizmo::OnClickDrag(const FInputDeviceRay& DragPos)
{
	// Early-out if there's no interaction - ie. arcball in gimbal rotation mode
	if (!bInInteraction)
	{
		return;
	}

	// Update Debug
	{
		DebugData.InteractionRay = DragPos.WorldRay;
		DebugData.InteractionScreenPos = DragPos.ScreenPosition;
	}

	UpdateCursorRotation(DragPos);

	int HitPartIndex = static_cast<int>(LastHitPart);
	check(HitPartIndex < OnClickDragFunctions.Num());

	if (OnClickDragFunctions[HitPartIndex])
	{
		if (bDeferDrag)
		{
			// defer drag function on next tick
			PendingDragFunction = [this, DragPos, HitPartIndex]()
			{
				Invoke(OnClickDragFunctions[HitPartIndex], this, DragPos);
			};
		}
		else
		{
			Invoke(OnClickDragFunctions[HitPartIndex], this, DragPos);
		}
	}
}

FInputRayHit UEditorTRSGizmo::CanBeginSingleClickAndDragSequence(const FInputDeviceRay& InPressPos)
{
	FInputRayHit RayHit;
	GetHitPartInternal(InPressPos, RayHit);

	return RayHit;
}

void UEditorTRSGizmo::OnDragStart(const FInputDeviceRay& InDragPos)
{
	UE_LOG(LogTransformGizmo, Verbose, TEXT("[%lli] OnDragStart"), GFrameCounter);
}

void UEditorTRSGizmo::OnClickRelease(const FInputDeviceRay& InReleasePos, bool bInIsDragOperation)
{
	const int HitPartIndex = static_cast<int>(LastHitPart);
	check(HitPartIndex < OnClickReleaseFunctions.Num());

	if (OnClickReleaseFunctions[HitPartIndex])
	{
		Invoke(OnClickReleaseFunctions[HitPartIndex], this, InReleasePos);
	}

	EndTransformEditSequence();

	bInInteraction = false;

	UpdateCursor(EGizmoElementInteractionState::Interacting, LastHitPart, true);

	if (HitTarget && LastHitPart != ETransformGizmoPartIdentifier::Default)
	{
		ResetSelectedStates(CurrentMode);

		UpdateSelectedState(true, LastHitPart);
		UpdateInteractingState(false, LastHitPart);

		UpdateSelectedState(true, GetCurrentModeLastHitPart(), true);
	}

	PendingDragFunction.Reset();
	EndDeltas();
}

void UEditorTRSGizmo::OnTerminateSingleClickAndDragSequence()
{
	if (!bInInteraction)
	{
		return;
	}

	if (StateTarget)
	{
		StateTarget->EndUpdate();
	}

	bInInteraction = false;

	if (HitTarget && LastHitPart != ETransformGizmoPartIdentifier::Default)
	{
		PendingDragFunction.Reset();
		
		using namespace UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals;
		UpdateInteractingState(false, LastHitPart);

		EndDeltas();
		UpdateCursor(EGizmoElementInteractionState::Interacting, LastHitPart, true);
	}
}

void UEditorTRSGizmo::OnClickRelease(const FInputDeviceRay& ReleasePos)
{
	// Intentionally empty
	UTransformGizmo::OnClickRelease(ReleasePos);
}

void UEditorTRSGizmo::BeginTransformEditSequence()
{
	UE_LOG(LogTransformGizmo, Verbose, TEXT("[%lli] BeginTransformEditSequence"), GFrameCounter);

	// Update Debug
	{
		DebugData.bIsEditing = true;
		DebugData.TransformStart = CurrentTransform;
	}

	if (ensure(ActiveTarget))
	{
		if (ActiveTarget->bSetPivotMode)
		{
			ActiveTarget->BeginPivotEditSequence();
		}
		else
		{
			ActiveTarget->BeginTransformEditSequence();
		}
	}

	if (ensure(StateTarget))
	{
		StateTarget->BeginUpdate();
	}

	// Capture starting state (after systems above have cached stuff)
	StartTransform = GetActiveTransform();
	CurrentTransform = StartTransform;

	UE_LOG(LogTransformGizmo, Verbose, TEXT("StartTransform.Scale: %.1f"), StartTransform.GetScale3D().X);
}

void UEditorTRSGizmo::EndTransformEditSequence()
{
	UE_LOG(LogTransformGizmo, Verbose, TEXT("[%lli] EndTransformEditSequence"), GFrameCounter);
	
	// Update Debug
	{
		DebugData.bIsEditing = false;
	}

	if (ensure(StateTarget))
	{
		StateTarget->EndUpdate();
	}

	if (ensure(ActiveTarget))
	{
		if (ActiveTarget->bSetPivotMode)
		{
			ActiveTarget->EndPivotEditSequence();
		}
		else
		{
			ActiveTarget->EndTransformEditSequence();
		}

		CurrentTransform = GetActiveTransform();
	}
}

const FTransformGizmoStyle& UEditorTRSGizmo::GetStyle() const
{
	return Style;
}

void UEditorTRSGizmo::SetStyle(const FTransformGizmoStyle& InStyle)
{
	Style = InStyle;
	Style.MakeValid(); // clamps some values, etc.

	ApplyStyle();
}

void UEditorTRSGizmo::OnClickPressAxis(const FInputDeviceRay& PressPos)
{
	if (!ensure(TranslateGroupElement))
	{
		return;
	}

	using namespace UE::Editor::InteractiveToolsFramework::Private;

	// Interaction Plane
	{
		UE::Geometry::FFrame3d Plane = TranslateGroupElement->MakePlane(CurrentTransform, GizmoViewContext, GetCoordinateSystem(), InteractionAxisList);
		if (IsAxisSingular(InteractionAxisList))
		{
			Plane = ModifyPlaneForView(Plane, GizmoViewContext, NormalToRemove);
		}

		InitializeInteractionPlane(Plane);

		AlignedInteractionPlane = InteractionPlane;

		// Store view plane
		ScreenPlane = UE::Geometry::FFrame3d(
			InteractionPlane.Origin,
			-GizmoViewContext->GetViewDirection(),
			GizmoViewContext->GetViewUp(),
			GizmoViewContext->GetViewRight());
	}

	InteractionAxisStartParam = GetNearestRayParamToInteractionAxis(PressPos);
	InteractionAxisCurrParam = InteractionAxisStartParam;

	// Interaction
	InteractionScreenObjectPos2D = GizmoViewContext->WorldToPixel(InteractionPlanarOrigin);

	// indirect manipulation uses a 2D approach instead as there's no guarantee to intersect a plane 
	if (bIndirectManipulation)
	{
		InteractionScreenCurrPos = PressPos.ScreenPosition;
		StartRotation = CurrentRotation = GetActiveTransform().GetRotation();
		bInInteraction = true;
		SetModeLastHitPart(EGizmoTransformMode::Translate, LastHitPart);
	}
	else
	{
		FVector::FReal HitDepth;
		if (GetRayParamIntersectionWithInteractionPlane(PressPos, HitDepth))
		{
			InteractionPlanarStartPoint = PressPos.WorldRay.Origin + PressPos.WorldRay.Direction * HitDepth;
			InteractionPlanarCurrPoint = InteractionPlanarStartPoint;

			// Update Debug
			if (GizmoLocals::DoDebugDraw())
			{
				DebugData.TransformStart.SetLocation(InteractionPlanarOrigin);
				DebugData.InteractionStart.SetLocation(InteractionPlanarStartPoint);
				DebugData.InteractionCurrent.SetLocation(InteractionPlanarStartPoint);
				DebugData.InteractionPlaneNormal = InteractionPlanarNormal;
			}
		}
	}

	if (TranslateGroupElement)
	{
		BeginTranslateDelta();
	}

	bInInteraction = true;
	SetModeLastHitPart(EGizmoTransformMode::Translate, LastHitPart);
}

void UEditorTRSGizmo::SnapTranslate(FVector& InOutWorldDelta, const EAxisList::Type InAxisList, const FRay& InRay) const
{
	UInteractiveGizmoManager* GizmoManager = GetGizmoManager();
	if (!GizmoManager)
	{
		return;
	}

	if (const USceneSnappingManager* SnapManager = USceneSnappingManager::Find(GizmoManager))
	{
		const FTransform& ActiveTransform = GetActiveTransform();

		FSceneSnapQueryRequest SnapRequest;
		SnapRequest.Transform = ActiveTransform;
		SnapRequest.RequestCoordinateSpace = GetCurrentPartCoordinateSystem();
		SnapRequest.RequestType = ESceneSnapQueryType::Position;
		SnapRequest.AxisList = InAxisList;
		SnapRequest.WorldRay = InRay;

		// Convert delta from World Space to the desired request space
		FVector PositionToSnap = InOutWorldDelta;
		if (SnapRequest.RequestCoordinateSpace == EToolContextCoordinateSystem::Local)
		{
			// Convert the delta to local space
			const FQuat Rotation = ActiveTransform.GetRotation();
			PositionToSnap = Rotation.Inverse() * InOutWorldDelta;

			SnapRequest.CoordinateTransform = ActiveTransform;
		}
		else if (SnapRequest.RequestCoordinateSpace == EToolContextCoordinateSystem::Screen)
		{
			const FQuat Rotation = FQuat(ScreenPlane.Rotation);

			// Set the coordinate transform to the screen plane rotation
			SnapRequest.CoordinateTransform.SetIdentity();
			SnapRequest.CoordinateTransform.SetRotation(Rotation);

			PositionToSnap = Rotation.Inverse() * InOutWorldDelta;
		}

		SnapRequest.Position = PositionToSnap;

		TArray<FSceneSnapQueryResult> SnapResults;
		if (SnapManager->ExecuteSceneSnapQuery(SnapRequest, SnapResults))
		{
			check(!SnapResults.IsEmpty());
			const FSceneSnapQueryResult& SnapResult = SnapResults.Last();

			// Convert the delta back to world space
			if (SnapResult.GetCoordinateSpace(SnapRequest) == EToolContextCoordinateSystem::Local)
			{
				const FQuat Rotation = ActiveTransform.GetRotation();
				InOutWorldDelta = Rotation * SnapResult.Position;
			}
			else if (SnapResult.GetCoordinateSpace(SnapRequest) == EToolContextCoordinateSystem::Screen)
			{
				const FQuat Rotation = FQuat(ScreenPlane.Rotation);
				InOutWorldDelta = Rotation * SnapResult.Position;
			}
			else
			{
				InOutWorldDelta = SnapResult.Position;
			}
		}
	}
}

void UEditorTRSGizmo::SnapRotateDelta(FQuat& InOutWorldDelta, const EAxisList::Type InAxisList) const
{
	UInteractiveGizmoManager* GizmoManager = GetGizmoManager();
	if (!GizmoManager)
	{
		return;
	}

	if (const USceneSnappingManager* SnapManager = USceneSnappingManager::Find(GizmoManager))
	{
		FSceneSnapQueryRequest SnapRequest;
		SnapRequest.RequestCoordinateSpace = GetCurrentPartCoordinateSystem();
		SnapRequest.RequestType = ESceneSnapQueryType::Rotation;
		SnapRequest.AxisList = InAxisList;
		SnapRequest.DeltaRotation = InOutWorldDelta;

		TArray<FSceneSnapQueryResult> SnapResults;
		if (SnapManager->ExecuteSceneSnapQuery(SnapRequest, SnapResults))
		{
			check(!SnapResults.IsEmpty());

			InOutWorldDelta = SnapResults.Last().DeltaRotation;
		}
	}
}

void UEditorTRSGizmo::SnapRotateAngleDelta(double& InOutAngleDelta, const EAxisList::Type InAxisList) const
{
	UInteractiveGizmoManager* GizmoManager = GetGizmoManager();
	if (!GizmoManager)
	{
		return;
	}

	if (const USceneSnappingManager* SnapManager = USceneSnappingManager::Find(GizmoManager))
	{
		FSceneSnapQueryRequest SnapRequest;
		SnapRequest.RequestCoordinateSpace = GetCurrentPartCoordinateSystem();
		SnapRequest.RequestType = ESceneSnapQueryType::RotationAngle;
		SnapRequest.AxisList = InAxisList;
		SnapRequest.RotationAngle = InOutAngleDelta;

		TArray<FSceneSnapQueryResult> SnapResults;
		if (SnapManager->ExecuteSceneSnapQuery(SnapRequest, SnapResults))
		{
			check(!SnapResults.IsEmpty());

			InOutAngleDelta = SnapResults.Last().RotationAngle;
		}
	}
}

void UEditorTRSGizmo::SnapScaleDelta(FVector& InOutLocalScaleDelta, const EAxisList::Type InAxisList, const FRay& InRay) const
{
	UInteractiveGizmoManager* GizmoManager = GetGizmoManager();
	if (!GizmoManager)
	{
		return;
	}

	IToolsContextQueriesAPI* QueriesAPI = GizmoManager->GetContextQueriesAPI();
	if (!QueriesAPI)
	{
		return;
	}

	if (const USceneSnappingManager* SnapManager = USceneSnappingManager::Find(GizmoManager))
	{
		FSceneSnapQueryRequest SnapRequest;

		// Scale is always in local space. If skew is possible, this might need to be revisited.
		SnapRequest.RequestCoordinateSpace = EToolContextCoordinateSystem::Local;
		SnapRequest.RequestType = ESceneSnapQueryType::Scale;
		SnapRequest.AxisList = InAxisList;
		SnapRequest.Scale = InOutLocalScaleDelta;
		SnapRequest.WorldRay = InRay;

		TArray<FSceneSnapQueryResult> SnapResults;
		if (SnapManager->ExecuteSceneSnapQuery(SnapRequest, SnapResults))
		{
			check(!SnapResults.IsEmpty());

			InOutLocalScaleDelta = SnapResults[0].Scale;
		}
	}
}

void UEditorTRSGizmo::OnSelectionChanged(const UTypedElementSelectionSet* InElementSelectionSet)
{
	if (InElementSelectionSet)
	{
		// Empty selection, terminate interaction
		if (InElementSelectionSet->GetNumSelectedElements() == 0)
		{
			OnTerminateDragSequence();
		}
	}
}

FTransform UEditorTRSGizmo::GetActiveTransform() const
{
	if (ActiveTarget)
	{
		Profiler->BeginScoped(UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::GetActiveTransformName);
		return ActiveTarget->GetTransform();
	}

	return FTransform();
}

EToolContextCoordinateSystem UEditorTRSGizmo::GetCurrentPartCoordinateSystem() const
{
	// Add exceptions here to the general rule of using the gizmo coordinate system
	if (LastHitPart == ETransformGizmoPartIdentifier::TranslateScreenSpace)
	{
		return EToolContextCoordinateSystem::Screen;
	}

	return GetCoordinateSystem();
}

void UEditorTRSGizmo::OnClickDragTranslateAxis(const FInputDeviceRay& DragPos)
{
	Profiler->BeginScoped(UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::DragTranslateAxisName);
	
	// indirect manipulation uses a 2D projection approach instead of plane intersection
	if (bIndirectManipulation)
	{
		const FVector2D PreviousScreenPos = InteractionScreenCurrPos;
		const FVector2D DragDir = DragPos.ScreenPosition - PreviousScreenPos;

		FVector2D XAxisDir = FVector2D::ZeroVector;
		FVector2D YAxisDir = FVector2D::ZeroVector;
		FVector2D ZAxisDir = FVector2D::ZeroVector;

		const float PixelToWorldRatio = UE::GizmoRenderingUtil::CalculateLocalPixelToWorldScale(GizmoViewContext, CurrentTransform.GetLocation(), true);

		if (Interaction.TranslateInteraction.Direction.IsSet())
		{
			FVector2D ScreenDirectionToUse = Interaction.TranslateInteraction.Direction.GetValue() * FVector2D(1,- 1);
			XAxisDir = ScreenDirectionToUse;
			YAxisDir = ScreenDirectionToUse;
			ZAxisDir = ScreenDirectionToUse;
		}
		else
		{
			XAxisDir = GetScreenProjectedAxis(GizmoViewContext, FVector::XAxisVector, CurrentTransform);
			YAxisDir = GetScreenProjectedAxis(GizmoViewContext, FVector::YAxisVector, CurrentTransform);
			ZAxisDir = GetScreenProjectedAxis(GizmoViewContext, FVector::ZAxisVector, CurrentTransform);
		}

		FVector Delta((InteractionAxisList == EAxisList::X) ? PixelToWorldRatio * FVector2D::DotProduct(XAxisDir, DragDir) : 0.0,
					  (InteractionAxisList == EAxisList::Y) ? PixelToWorldRatio * FVector2D::DotProduct(YAxisDir, DragDir) : 0.0,
					  (InteractionAxisList == EAxisList::Z) ? PixelToWorldRatio * FVector2D::DotProduct(ZAxisDir, DragDir) : 0.0);
		Delta = CurrentRotation * Delta;

		FTransform CurrentTransformCopy = GetActiveTransform();
		CurrentTransformCopy.AddToTranslation(Delta);

		SnapTranslate(Delta, InteractionAxisList, DragPos.WorldRay);

		ApplyTranslateDelta(Delta);

		InteractionScreenCurrPos = Delta.IsNearlyZero() ? PreviousScreenPos : DragPos.ScreenPosition;
	}
	else
	{
		FVector::FReal HitDepth;
		if (GetRayParamIntersectionWithInteractionPlane(DragPos, HitDepth))
		{
			FVector HitPoint = DragPos.WorldRay.Origin + DragPos.WorldRay.Direction * HitDepth;
	
			const FVector DeltaToStart = HitPoint - InteractionPlanarStartPoint;
			const FVector AxisToRemove = NormalToRemove * FVector::DotProduct(DeltaToStart, NormalToRemove);
	
			HitPoint -= AxisToRemove;
	
			FVector Delta = ComputePlanarTranslateDelta(InteractionPlanarCurrPoint, HitPoint);
	
			FTransform CurrentTransformCopy = GetActiveTransform();
			CurrentTransformCopy.AddToTranslation(Delta);

			SnapTranslate(Delta, InteractionAxisList, DragPos.WorldRay);

			const FTransform CameraTransform(GizmoViewContext->GetViewMatrix());
			const FVector DeltaBeforeCameraMove = CameraTransform.InverseTransformPosition(Delta);

			ApplyTranslateDelta(Delta);

			const FTransform NewCameraTr(GizmoViewContext->GetViewMatrix());
			const FVector DeltaAfterCameraMove = NewCameraTr.InverseTransformPosition(Delta);
			// Compute DeltaCam: this is used to compensate for potential camera movement which might happen during ApplyTranslateDelta.
			// Should be zero vector for most drag operations.
			const FVector DeltaCam = DeltaAfterCameraMove - DeltaBeforeCameraMove;
			Delta += DeltaCam;

			// Re-use Delta here, as it's already been applied (so any invalid value returned here has no effect)
			FVector TranslateDeltaFromStart = InteractionPlanarCurrPoint - InteractionPlanarStartPoint;
			const FQuat Rotation = GetActiveTransform().GetRotation();
			TranslateDeltaFromStart = Rotation.Inverse() * TranslateDeltaFromStart;
	
			using namespace UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals;

			InteractionPlanarCurrPoint += Delta;
	
			// Update Debug
			if (GizmoLocals::DoDebugDraw())
			{
				DebugData.InteractionCurrent.SetLocation(InteractionPlanarCurrPoint);
			}
		}
	}

	if (TranslateGroupElement)
	{
		UpdateTranslateDelta();
	}
}

void UEditorTRSGizmo::OnClickReleaseTranslateAxis(const FInputDeviceRay& InReleasePos)
{
	if (TranslateGroupElement)
    {
		// Update Debug
		if (GizmoLocals::DoDebugDraw()
			&& GetDefault<UEditorTRSSettings>()->Debug.bFreezeDelta)
		{
			DebugData.LastHitDeltaParts.Reset();
			DebugData.LastHitDeltaParts.Emplace(LastHitPart);
		}
		else
		{
			TranslateGroupElement->EndDelta();
		}
    }

	bInInteraction = false;
}

void UEditorTRSGizmo::OnClickPressTranslatePlanar(const FInputDeviceRay& PressPos)
{
	OnClickPressPlanar(PressPos);

	if (TranslateGroupElement)
	{
		BeginTranslateDelta();
	}
}

void UEditorTRSGizmo::OnClickDragTranslatePlanar(const FInputDeviceRay& DragPos)
{
	Profiler->BeginScoped(UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::DragTranslatePlanarName);
	
	FVector::FReal HitDepth;
	if (GetRayParamIntersectionWithInteractionPlane(DragPos, HitDepth))
	{
		const FVector HitPoint = DragPos.WorldRay.Origin + DragPos.WorldRay.Direction * HitDepth;
		FVector Delta = ComputePlanarTranslateDelta(InteractionPlanarCurrPoint, HitPoint);

		FTransform CurrentTransformCopy = GetActiveTransform();
		CurrentTransformCopy.AddToTranslation(Delta);

		SnapTranslate(Delta, InteractionAxisList, DragPos.WorldRay);

		const FTransform CameraTransform(GizmoViewContext->GetViewMatrix());
		const FVector DeltaBeforeCameraMove = CameraTransform.InverseTransformPosition(Delta);

		ApplyTranslateDelta(Delta);

		const FTransform NewCameraTr(GizmoViewContext->GetViewMatrix());
		const FVector DeltaAfterCameraMove = NewCameraTr.InverseTransformPosition(Delta);
		// Compute DeltaCam: this is used to compensate for potential camera movement which might happen during ApplyTranslateDelta.
		// Should be zero vector for most drag operations.
		const FVector DeltaCam = DeltaAfterCameraMove - DeltaBeforeCameraMove;
		Delta += DeltaCam;

		// Update cached transform
		CurrentTransform = GetActiveTransform();

		if (TranslateGroupElement)
		{
			UpdateTranslateDelta();
		}

		InteractionPlanarCurrPoint += Delta;

		// Update Debug
		if (GizmoLocals::DoDebugDraw())
		{
			DebugData.InteractionCurrent.SetLocation(InteractionPlanarCurrPoint);
		}
	}
}

void UEditorTRSGizmo::OnClickReleaseTranslatePlanar(const FInputDeviceRay& InReleasePos)
{
	if (TranslateGroupElement)
	{
		// Update Debug
		if (GizmoLocals::DoDebugDraw()
			&& GetDefault<UEditorTRSSettings>()->Debug.bFreezeDelta)
		{
			DebugData.LastHitDeltaParts.Reset();
			DebugData.LastHitDeltaParts.Emplace(LastHitPart);
		}
		else
		{
			TranslateGroupElement->EndDelta();
		}
	}

	bInInteraction = false;
}

void UEditorTRSGizmo::OnClickPressScreenSpaceTranslate(const FInputDeviceRay& PressPos)
{
	check(GizmoViewContext);

	InteractionPlanarOrigin = CurrentTransform.GetLocation();
	InteractionPlanarNormal = -GizmoViewContext->GetViewDirection();
	InteractionPlanarAxisX = GizmoViewContext->GetViewUp();
	InteractionPlanarAxisY = GizmoViewContext->GetViewRight();
	InteractionAxisList = EAxisList::Screen;

	// Store view plane
	ScreenPlane = UE::Geometry::FFrame3d(
		InteractionPlane.Origin,
		-GizmoViewContext->GetViewDirection(),
		GizmoViewContext->GetViewUp(),
		GizmoViewContext->GetViewRight());

	if (TranslateGroupElement)
	{
		BeginTranslateDelta();
	}

	OnClickPressPlanar(PressPos);
}

void UEditorTRSGizmo::OnClickDragScreenSpaceTranslate(const FInputDeviceRay& DragPos)
{
	Profiler->BeginScoped(UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::DragTranslateUniformName);
	
	OnClickDragTranslatePlanar(DragPos);

	if (TranslateGroupElement)
	{
		UpdateTranslateDelta();
	}
}

void UEditorTRSGizmo::OnClickReleaseScreenSpaceTranslate(const FInputDeviceRay& InReleasePos)
{
	if (TranslateGroupElement)
	{
		// Update Debug
		if (GizmoLocals::DoDebugDraw()
			&& GetDefault<UEditorTRSSettings>()->Debug.bFreezeDelta)
		{
			DebugData.LastHitDeltaParts.Reset();
			DebugData.LastHitDeltaParts.Emplace(LastHitPart);
		}
		else
		{
			TranslateGroupElement->EndDelta();
		}
	}
	
	bInInteraction = false;
}

void UEditorTRSGizmo::OnClickPressRotateAxis(const FInputDeviceRay& InPressPos)
{
	const EAxis::Type Axis = GetAxisForPart(LastHitPart);
	if (!ensure(Axis != EAxis::None))
	{
		bTrySwitchingToNormalPull = false;
		bInInteraction = false;
		return;
	}

	DebugData.bDebugRotate = true;

	// initialize pull data
	InteractionScreenAxisDirection = GetScreenRotateAxisDir2(InPressPos);
	InteractionAxisList = EAxisList::FromAxis(Axis, AxisDisplayInfo::GetAxisDisplayCoordinateSystem());
	InteractionScreenStartPos = InteractionScreenCurrPos = InPressPos.ScreenPosition;
	InteractionDelta = FVector::ZeroVector;
	ViewToAlignedSign = FVector::OneVector;
	AlignedInteractionAngleOffset = InteractionStartAngle = InteractionCurrAngle = 0.0;
	SetRotateMode(EAxisRotateMode::Pull);

	UGizmoElementRotateAxis* Element = RotateAxisSetElement->GetAxisElement(Axis);
	if (!Element)
	{
		return;
	}

	// Interaction Plane
	{
		// Capture the initial, axis-aligned plane
		const UE::Geometry::FFrame3d Plane = Element->MakePlane(CurrentTransform, GizmoViewContext, GetCoordinateSystem(), GetRotationContext());
		InitializeInteractionPlane(Plane);

		// Store aligned plane
		AlignedInteractionPlane = InteractionPlane;
		AlignedInteractionPlanarNormal = InteractionPlanarNormal;
		AlignedInteractionPlanarAxisX = InteractionPlanarAxisX;
		AlignedInteractionPlanarAxisY = InteractionPlanarAxisY;

		// Store view plane
		ScreenPlane = UE::Geometry::FFrame3d(
			InteractionPlane.Origin,
			-GizmoViewContext->GetViewDirection(),
			GizmoViewContext->GetViewUp(),
			GizmoViewContext->GetViewRight());

		// If we're doing a screen-space arc, re-initialize the plane
		if (DefaultRotateMode == EAxisRotateMode::ScreenArc)
		{
			InitializeInteractionPlane(EAxisList::Screen);
		}
	}

	// initialize arc/mixed data
	const bool bRotatePull = bIndirectManipulation || DefaultRotateMode == EAxisRotateMode::Pull;
	const bool bCanRotateArc = OnClickPressRotateArc(InPressPos, AlignedInteractionPlanarNormal, InteractionPlanarAxisX, InteractionPlanarAxisY, Axis);
	if (!bRotatePull)
	{
		if (bCanRotateArc)
		{
			SetRotateMode(DefaultRotateMode);
		}
	}

	if (GizmoLocals::DoDebugDraw())
	{
		UE::Editor::GizmoMath::ComputePointOnCircleFromScreen(
			GizmoViewContext,
			InteractionScreenStartPos,
			200.0,
			AlignedInteractionPlane,
			DebugData.Test3);		
	}

	// Begin element deltas
	BeginRotateAxisDelta(Element);

	bTrySwitchingToNormalPull = bIndirectManipulation && RotateMode == EAxisRotateMode::Pull;

	bInInteraction = true;

	SetModeLastHitPart(EGizmoTransformMode::Rotate, LastHitPart);
}

void UEditorTRSGizmo::OnClickPressScaleXAxis(const FInputDeviceRay& PressPos)
{
	InteractionAxisList = EAxisList::X;
	InteractionAxisOrigin = CurrentTransform.GetLocation();
	InteractionAxisDirection = GetWorldAxis(FVector::XAxisVector);
	OnClickPressScale(PressPos);
}

void UEditorTRSGizmo::OnClickPressScaleYAxis(const FInputDeviceRay& PressPos)
{
	InteractionAxisList = EAxisList::Y;
	InteractionAxisOrigin = CurrentTransform.GetLocation();
	InteractionAxisDirection = GetWorldAxis(FVector::YAxisVector);
	OnClickPressScale(PressPos);
}

void UEditorTRSGizmo::OnClickPressScaleZAxis(const FInputDeviceRay& PressPos)
{
	InteractionAxisList = EAxisList::Z;
	InteractionAxisOrigin = CurrentTransform.GetLocation();
	InteractionAxisDirection = GetWorldAxis(FVector::ZAxisVector);

	OnClickPressScale(PressPos);
}

void UEditorTRSGizmo::OnClickPressScaleXYPlanar(const FInputDeviceRay& PressPos)
{
	InteractionAxisList = EAxisList::XY;
	OnClickPressScale(PressPos);
}

void UEditorTRSGizmo::OnClickPressScaleYZPlanar(const FInputDeviceRay& PressPos)
{
	InteractionAxisList = EAxisList::YZ;
	OnClickPressScale(PressPos);
}

void UEditorTRSGizmo::OnClickPressScaleXZPlanar(const FInputDeviceRay& PressPos)
{
	InteractionAxisList = EAxisList::XZ;
	OnClickPressScale(PressPos);
}

void UEditorTRSGizmo::OnClickPressScalePlanar(const FInputDeviceRay& PressPos)
{
	OnClickPressScale(PressPos);
}

void UEditorTRSGizmo::OnClickPressScale(const FInputDeviceRay& PressPos)
{
	if (!ensure(ScaleGroupElement))
	{
		return;
	}

	constexpr bool bLogScale = UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::bLogScale;

	bInInteraction = true;
	constexpr bool bUseScreenSpaceScaling = UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::bUseScreenspaceScaling;

	FVector2D ScreenAxisDirection = FVector2D::ZeroVector;
	FVector AxisDirection = FVector::ZeroVector;

	const bool bEnableX = static_cast<uint8>(InteractionAxisList) & static_cast<uint8>(EAxisList::X);
	const bool bEnableY = static_cast<uint8>(InteractionAxisList) & static_cast<uint8>(EAxisList::Y);
	const bool bEnableZ = static_cast<uint8>(InteractionAxisList) & static_cast<uint8>(EAxisList::Z);
	const bool bEnableAll = bEnableX && bEnableY && bEnableZ;

	if (bEnableAll)
	{
		ScreenAxisDirection = Interaction.ScaleInteraction.Direction * FVector2D(1, - 1);
		AxisDirection = FVector::UpVector;
	}
	else
	{
		if (InteractionAxisList & EAxisList::X)
		{
			ScreenAxisDirection += GetScreenProjectedAxis(GizmoViewContext, FVector::XAxisVector, CurrentTransform);
			AxisDirection += GetWorldAxis(FVector::XAxisVector);
		}

		if (InteractionAxisList & EAxisList::Y)
		{
			ScreenAxisDirection += GetScreenProjectedAxis(GizmoViewContext, FVector::YAxisVector, CurrentTransform);
			AxisDirection += GetWorldAxis(FVector::YAxisVector);
		}

		if (InteractionAxisList & EAxisList::Z)
		{
			ScreenAxisDirection += GetScreenProjectedAxis(GizmoViewContext, FVector::ZAxisVector, CurrentTransform);
			AxisDirection += GetWorldAxis(FVector::ZAxisVector);
		}
	}

	InteractionScreenAxisDirection = ScreenAxisDirection.GetSafeNormal();
	InteractionScreenStartPos = InteractionScreenEndPos = InteractionScreenCurrPos = PressPos.ScreenPosition;

	InteractionAxisDirection = AxisDirection.GetSafeNormal();

	InteractionDelta = FVector::ZeroVector;
	InteractionBidirection = FVector::ZeroVector;
	InteractionReferencePointOffsetDistance = 0.0;
	InteractionStartSign = 1.0;

	using namespace UE::Editor::InteractiveToolsFramework::Private;

	// Interaction Plane
	{
		UE::Geometry::FFrame3d Plane = ScaleGroupElement->MakePlane(CurrentTransform, GizmoViewContext, GetCoordinateSystem(), InteractionAxisList);
		if (IsAxisSingular(InteractionAxisList))
		{
			Plane = ModifyPlaneForView(Plane, GizmoViewContext, NormalToRemove);
		}

		InitializeInteractionPlane(Plane);
	}

	// Interaction
	InteractionScreenObjectPos2D = GizmoViewContext->WorldToPixel(InteractionPlanarOrigin);

	// Determine bi-direction/mirror line
	if (Interaction.ScaleInteraction.DistanceType == EGizmoElementScaleDistanceType::Directional)
	{
		const FVector2D Bidirection2D = FVector2D(-InteractionScreenAxisDirection.Y, InteractionScreenAxisDirection.X).GetSafeNormal();
		InteractionBidirection2D = Bidirection2D;

		const FVector2D BidirectionPoint2D = InteractionScreenObjectPos2D + Bidirection2D * 100.0f;

		DebugData.Test2 = BidirectionPoint2D;

		// @note: we still need to project this to the interaction plane later
		FVector BidirectionPoint = TransformGizmoLocals::DeprojectScreenToWorld(BidirectionPoint2D, GizmoViewContext);

		FInputDeviceRay BidirectionIntersectionRay = PressPos;
		BidirectionIntersectionRay.WorldRay.Direction = (BidirectionPoint - BidirectionIntersectionRay.WorldRay.Origin).GetSafeNormal();

		FVector::FReal HitDepth;
		if (GetRayParamIntersectionWithInteractionPlane(BidirectionIntersectionRay, HitDepth))
		{
			const FVector HitPoint = BidirectionIntersectionRay.WorldRay.Origin + BidirectionIntersectionRay.WorldRay.Direction * HitDepth;
			InteractionBidirection = (HitPoint - InteractionPlanarOrigin).GetSafeNormal();
		}
	}

	// @see: UGizmoElementScaleAxis::ApplyStyle
	InteractionDeltaDivisor = Style.ScaleStyle.AxisStyle.AxisOffsetFromCenter + Style.ScaleStyle.AxisStyle.AxisLength * Style.AxisSizeMultiplier * GetSizeCoefficient();

	FVector::FReal HitDepth;
	if (GetRayParamIntersectionWithInteractionPlane(PressPos, HitDepth))
	{
		const FVector HitPoint = PressPos.WorldRay.Origin + PressPos.WorldRay.Direction * HitDepth;
		InteractionPlanarStartPoint = InteractionPlanarCurrPoint = HitPoint;
		InteractionPlanarStartPoint2D = GizmoViewContext->WorldToPixel(InteractionPlanarStartPoint);

		if (Interaction.ScaleInteraction.DistanceSource == EGizmoElementScaleDistanceSource::FromStart)
		{
			// Distance is from the start, so we init to 0.0
			InteractionPlanarStartDistance = InteractionPlanarCurrDistance = 0.0;
			InteractionReferencePointOffsetDistance = -InteractionDeltaDivisor;
		}
		else // From Origin
		{
			// Otherwise, we use the distance to object origin (which is also the interaction plane origin)

			if constexpr (TransformGizmoLocals::bUseScreenspaceScaling)
			{
				InteractionPlanarStartDistance = InteractionPlanarCurrDistance = FMath::Max(
					UE_DOUBLE_KINDA_SMALL_NUMBER,
					FVector2D::Distance(PressPos.ScreenPosition, InteractionScreenObjectPos2D));
			}
			else // 3D space
			{
				InteractionPlanarStartDistance = InteractionPlanarCurrDistance = FMath::Max(
					UE_DOUBLE_KINDA_SMALL_NUMBER,
					FVector::Distance(InteractionPlanarStartPoint, InteractionPlanarOrigin));
			}

			InteractionReferencePointOffsetDistance = InteractionPlanarStartDistance - InteractionDeltaDivisor;
		}

		UE_CLOG(bLogScale, LogTransformGizmo, Verbose, TEXT("[%lli] BeginCapture: Offset: %.1f"), GFrameCounter, InteractionReferencePointOffsetDistance);
		UE_CLOG(bLogScale, LogTransformGizmo, Verbose, TEXT("[%lli] BeginCapture: StartRadius: %.1f | DeltaDivisor: %.1f"), GFrameCounter, InteractionPlanarStartDistance, InteractionDeltaDivisor);
	}

	// Set initial screen-space sign
	if (Interaction.ScaleInteraction.DistanceSource == EGizmoElementScaleDistanceSource::FromStart)
	{
		if (bEnableAll && bUseScreenSpaceScaling)
		{
			InteractionStartSign = 1.0;
		}
	}

	BeginScaleDelta();

	SetModeLastHitPart(EGizmoTransformMode::Scale, LastHitPart);
}

void UEditorTRSGizmo::OnClickDragScale(const FInputDeviceRay& DragPos)
{
	using namespace UE::Editor::InteractiveToolsFramework::Private;
	Profiler->BeginScoped(TransformGizmoLocals::DragScaleAxisName);

	constexpr bool bLogScale = TransformGizmoLocals::bLogScale;

	FVector2D ScreenDelta = DragPos.ScreenPosition - InteractionScreenCurrPos;

	InteractionScreenCurrPos = DragPos.ScreenPosition;
	InteractionScreenEndPos += ScreenDelta;

	// We adjust the ref point so that it's pushed back from it's original location, by the InteractionDeltaDivisor, in the opposite direction to the cursor to ref point 
	FVector DistanceReferencePoint =
		Interaction.ScaleInteraction.DistanceSource == EGizmoElementScaleDistanceSource::FromStart
		? InteractionPlanarStartPoint
		: InteractionPlanarOrigin;

	FVector2D DistanceReferencePoint2D =
		Interaction.ScaleInteraction.DistanceSource == EGizmoElementScaleDistanceSource::FromStart
		? InteractionScreenStartPos
		: InteractionScreenObjectPos2D;

	FVector2D DirectionAxis2D =
		!bIndirectManipulation
		? InteractionScreenAxisDirection
		: Interaction.ScaleInteraction.Direction * FVector2D(1, -1);

	double DistanceToReferencePoint = 0.0;
	double DistanceToReferencePoint2D = 0.0; // In screen-space
	FVector DirectionToOrigin = FVector::ZeroVector;

	// The distance for delta calculations is based upon an offset so that it's a fraction of a constant length, rather than a variable fraction based on the start cursor distance to some reference point.
	const double OffsetScreenStartDistance = InteractionPlanarStartDistance - InteractionReferencePointOffsetDistance;
	double OffsetScreenCurrDistance = InteractionPlanarCurrDistance - InteractionReferencePointOffsetDistance;

	// Attempt 3D plane intersection
	FVector CursorPlaneHitPos = FVector::ZeroVector;
	FVector::FReal HitDepth;
	const bool bHitPlane = GetRayParamIntersectionWithInteractionPlane(DragPos, HitDepth);
	if (bHitPlane)
	{
		CursorPlaneHitPos = DragPos.WorldRay.Origin + DragPos.WorldRay.Direction * HitDepth;
		InteractionPlanarCurrPoint = CursorPlaneHitPos;
	}

	if (Interaction.ScaleInteraction.DistanceType == EGizmoElementScaleDistanceType::Directional)
	{
		const FVector2D Bidirection2D = FVector2D(-InteractionScreenAxisDirection.Y, InteractionScreenAxisDirection.X).GetSafeNormal();
		if (!Bidirection2D.IsNearlyZero())
		{
			// @todo: move to GizmoMath (as FVector2D overload)
			auto NearestPointOnLine2D = [&](
				const FVector2D& LineOrigin,
				const FVector2D& LineDirection,
				const FVector2D& QueryPoint,
				FVector2D& NearestPointOut,
				float& LineParameterOut)
			{
				const double LineParameter = FVector2D::DotProduct((QueryPoint - LineOrigin), LineDirection);
				NearestPointOut = LineOrigin + LineParameter * LineDirection;
				LineParameterOut = static_cast<float>(LineParameter);
				return NearestPointOut;
			};

			FVector2D NearestPoint2D;
			float DistanceToNearestPoint;
			NearestPointOnLine2D(DistanceReferencePoint2D, Bidirection2D, InteractionScreenCurrPos, NearestPoint2D, DistanceToNearestPoint);

			// Distance along direction/axis
			DistanceToReferencePoint = FVector::DotProduct(InteractionAxisDirection, (CursorPlaneHitPos - DistanceReferencePoint));
			DistanceToReferencePoint2D = FVector2D::DotProduct(DirectionAxis2D, (DragPos.ScreenPosition - DistanceReferencePoint2D));

			UE_CLOG(bLogScale, LogTransformGizmo, Verbose, TEXT("DistanceToRef2D: %.1f | DistanceToRef: %.1f"), DistanceToReferencePoint2D, DistanceToReferencePoint);

			// Update Debug
			if (GizmoLocals::DoDebugDraw())
			{
				DebugData.Test2 = NearestPoint2D;
			}

			FVector NearestPoint = UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::DeprojectScreenToWorld(NearestPoint2D, GizmoViewContext);

			FInputDeviceRay BidirectionIntersectionRay = DragPos;
			BidirectionIntersectionRay.WorldRay.Direction = (NearestPoint - BidirectionIntersectionRay.WorldRay.Origin).GetSafeNormal();

			if (bHitPlane && GetRayParamIntersectionWithInteractionPlane(BidirectionIntersectionRay, HitDepth))
			{
				DistanceReferencePoint = NearestPoint;
			}
		}
	}
	else if (Interaction.ScaleInteraction.DistanceType == EGizmoElementScaleDistanceType::Linear)
	{
		// Distance to reference point is the distance to the interaction plane origin
		DistanceToReferencePoint = FVector::Distance(CursorPlaneHitPos, InteractionPlanarOrigin);
		DistanceToReferencePoint2D = FVector2D::Distance(GizmoViewContext->WorldToPixel(CursorPlaneHitPos), InteractionScreenObjectPos2D);
	}

	DirectionToOrigin = (DistanceReferencePoint - InteractionPlanarCurrPoint).GetSafeNormal();

	InteractionPlanarCurrDistance = DistanceToReferencePoint2D;
	OffsetScreenCurrDistance = InteractionPlanarCurrDistance - InteractionReferencePointOffsetDistance;

	// Update Debug
	if (GizmoLocals::DoDebugDraw())
	{
		DebugData.ReferencePoint = DistanceReferencePoint;
	}

	FVector ScaleDelta = FVector::ZeroVector;
	FVector AxisMultiplier = UE::Editor::GizmoMath::GetAxisMultiplier(InteractionAxisList);

	double ScaleSign = InteractionStartSign;

	double RadialDeltaFromStart = (OffsetScreenCurrDistance / OffsetScreenStartDistance) - ScaleSign;
	RadialDeltaFromStart *= ScaleSign; // Flips the sign if the interaction is in the opposite direction

	ScaleDelta = RadialDeltaFromStart * AxisMultiplier;
	FVector PreSnapScaleDelta = ScaleDelta;

	SnapScaleDelta(ScaleDelta, InteractionAxisList);

	const FVector PreviousAppliedDeltaScale = InteractionDelta;
	InteractionDelta = ScaleDelta;

	EGizmoTransformScaleType ScaleType = EGizmoTransformScaleType::Default;
	{
		// Check for explicit override
		if (Interaction.ScaleInteraction.ScaleType.IsSet())
		{
			ScaleType = Interaction.ScaleInteraction.ScaleType.GetValue();
		}
		else if (TransformGizmoSource)
		{
			ScaleType = TransformGizmoSource->GetScaleType();
		}
	}

	ModifyScaleDeltaForScaleType(ScaleType, PreviousAppliedDeltaScale, ScaleDelta);

	UE_CLOG(bLogScale, LogTransformGizmo, Verbose, TEXT("PreSnapDelta: %s | Delta: %s"),
		*PreSnapScaleDelta.ToString(),
		*ScaleDelta.ToString());

	UE_CLOG(bLogScale, LogTransformGizmo, Verbose, TEXT("ScaleSign: %.3f | StartR: %.3f | CurrentR: %.3f | R: %.3f | InteractionD: %s | Divisor: %.3f | ScaleD: %s"),
		ScaleSign,
		OffsetScreenStartDistance,
		OffsetScreenCurrDistance,
		RadialDeltaFromStart,
		*InteractionDelta.ToString(),
		InteractionDeltaDivisor,
		*ScaleDelta.ToString());


	if (ScaleDelta.X != 0.0 || ScaleDelta.Y != 0.0 || ScaleDelta.Z != 0.0)
	{
		FVector PreDeltaScale = GetActiveTransform().GetScale3D();

		ApplyScaleDelta(ScaleDelta);

		FVector PostDeltaScale = GetActiveTransform().GetScale3D();

		UE_CLOG(bLogScale, LogTransformGizmo, Verbose, TEXT("[%lli] UpdateCapture: ScaleDelta: %s | Pre: %s | Post: %s"), GFrameCounter, *ScaleDelta.ToString(), *PreDeltaScale.ToString(), *PostDeltaScale.ToString());
	}

	UpdateScaleDelta();

	UE_CLOG(bLogScale, LogTransformGizmo, Verbose, TEXT("[%lli] UpdateCapture: ScreenToWorldDistanceMultiplier: %.1f"), GFrameCounter, DistanceToReferencePoint);

	// Update Debug
	if (GizmoLocals::DoDebugDraw())
	{
		DebugData.InteractionCurrent.SetLocation(CursorPlaneHitPos);
		DebugData.InteractionPlaneNormal = InteractionPlanarNormal;
	}
}

void UEditorTRSGizmo::OnClickReleaseScaleAxis(const FInputDeviceRay& ReleasePos)
{
	UpdateAllScaleAxis();

	bInInteraction = false;

	if (ScaleGroupElement)
	{
		// Update Debug
		if (GizmoLocals::DoDebugDraw()
			&& GetDefault<UEditorTRSSettings>()->Debug.bFreezeDelta)
		{
			DebugData.LastHitDeltaParts.Reset();
			DebugData.LastHitDeltaParts.Emplace(LastHitPart);
		}
		else
		{
			ScaleGroupElement->EndDelta();
		}
	}
}

void UEditorTRSGizmo::OnClickReleaseScalePlanar(const FInputDeviceRay& ReleasePos)
{
	UpdateAllScaleAxis();

	bInInteraction = false;

	if (ScaleGroupElement)
	{
		// Update Debug
		if (GizmoLocals::DoDebugDraw()
			&& GetDefault<UEditorTRSSettings>()->Debug.bFreezeDelta)
		{
			DebugData.LastHitDeltaParts.Reset();
			DebugData.LastHitDeltaParts.Emplace(LastHitPart);
		}
		else
		{
			ScaleGroupElement->EndDelta();
		}
	}
}

void UEditorTRSGizmo::OnClickReleaseScaleXYZ(const FInputDeviceRay& ReleasePos)
{
	UpdateAllScaleAxis();

	bInInteraction = false;

	if (ScaleGroupElement)
	{
		// Update Debug
		if (GizmoLocals::DoDebugDraw()
			&& GetDefault<UEditorTRSSettings>()->Debug.bFreezeDelta)
		{
			DebugData.LastHitDeltaParts.Reset();
			DebugData.LastHitDeltaParts.Emplace(LastHitPart);
		}
		else
		{
			ScaleGroupElement->EndDelta();
		}
	}
}

FVector UEditorTRSGizmo::ComputeScaleDelta(const FVector2D& InStartPos, const FVector2D& InEndPos, FVector2D& OutScreenDelta)
{
	const FVector2D DragDir = InEndPos - InStartPos;
	const double ScaleDelta = FVector2D::DotProduct(InteractionScreenAxisDirection, DragDir);

	const FVector Scale(
		(InteractionAxisList & EAxisList::X) ? ScaleDelta : 0.0f,
		(InteractionAxisList & EAxisList::Y) ? ScaleDelta : 0.0f,
		(InteractionAxisList & EAxisList::Z) ? ScaleDelta : 0.0f);

	const FVector::FReal ScaleMax = Scale.GetMax();
	const FVector::FReal ScaleMin = Scale.GetMin();
	const FVector::FReal ScaleApplied = (ScaleMax > -ScaleMin) ? ScaleMax : ScaleMin;

	OutScreenDelta = InteractionScreenAxisDirection * ScaleApplied;

	return Scale;
}

void UEditorTRSGizmo::ModifyScaleDeltaForScaleType(const EGizmoTransformScaleType InScaleType, const FVector& InPreviousDelta, FVector& InOutScaleDelta)
{
	check(ActiveTarget);

	const FVector& StartObjectScale = StartTransform.GetScale3D();
	const FVector& CurrentObjectScale = CurrentTransform.GetScale3D();

	// Start and current scale info for current selection might be unavailable/unreliable.
	// e.g. some editors might empty current selection when interacting with certain elements (e.g. Control Rig).
	// Fallback is "Default" scaling (see bIsPercentageBasedScale below)
	const bool bScaleInfoAvailable = !(StartObjectScale.IsZero() && CurrentObjectScale.IsZero());

	// Get the global setting so we don't double-up any calculations, otherwise we can use custom logic for user-overridden percentage based scaling
	const bool bIsGlobalPercentageBasedScale = GEditor->UsePercentageBasedScaling();
	const bool bIsPercentageBasedScale = InScaleType == EGizmoTransformScaleType::PercentageBased && bScaleInfoAvailable;

	float AdjustedScaleMultiplier = 1.0f;
	if (bIsPercentageBasedScale && bIsGlobalPercentageBasedScale)
	{
		AdjustedScaleMultiplier = 100.0f;
	}

	// Modifier because it may flip existing signs, rather than just setting to this value (ie. it doesn't pre-abs the value being affected)
	FVector ScaleSignModifier = FVector::OneVector;

	if (!bIsGlobalPercentageBasedScale)
	{
		// @todo: calculate once on begin transform
		// Compensate for scale sign for directional scale, where scaling "up" effectively means "more negative" if the original scale is negative
		constexpr bool bApplyDirectionalScale = true;
		if constexpr (bApplyDirectionalScale)
		{
			const FVector OriginalScale = StartTransform.GetScale3D();
			const FVector OriginalScaleSign = OriginalScale.GetSignVector();

			int8 UniformSign = 1;
			if (!UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::GetEffectiveSignForAxisList(InteractionAxisList, OriginalScaleSign, UniformSign))
			{
				ScaleSignModifier = OriginalScaleSign;
			}
		}
	}

	if (bIsPercentageBasedScale && !bIsGlobalPercentageBasedScale)
	{
		const FVector& DeltaFromStart = InteractionDelta;

		// Work out the *intended* scale, assumes UTransformProxy returns a correct Transform Scale
		const FVector TargetScale = StartObjectScale * (FVector::OneVector + DeltaFromStart);

		InOutScaleDelta = TargetScale - CurrentObjectScale;

		UE_CLOG(
			UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::bLogScale,
			LogTransformGizmo, Verbose, TEXT("DeltaFromStart: %s | StartObjScale: %s | CurrentObjScale: %s | TargetScale: %s | ThisDelta: %s | AdjustedSignedThisDelta: %s"),
				*DeltaFromStart.ToCompactString(),
				*StartObjectScale.ToCompactString(),
				*CurrentObjectScale.ToCompactString(),
				*TargetScale.ToCompactString(),
				*InOutScaleDelta.ToCompactString(),
				*(InOutScaleDelta * ScaleSignModifier).ToCompactString());
	}
	// Percentage mode is based on a fraction of the already-applied scale
	else if (bIsPercentageBasedScale)
	{
		InOutScaleDelta = (FVector::OneVector + InOutScaleDelta) / (FVector::OneVector + InPreviousDelta);
		InOutScaleDelta -= FVector::OneVector;
	}
	// Offset mode is based on a fraction of the divisor
	else
	{
		InOutScaleDelta -= InPreviousDelta;
		InOutScaleDelta *= Interaction.ScaleInteraction.Multiplier; // Multiplier only applies to offset scale type
	}

	InOutScaleDelta *= AdjustedScaleMultiplier;
	InOutScaleDelta *= ScaleSignModifier;
}

void UEditorTRSGizmo::ApplyScaleDelta(const FVector& InScaleDelta)
{
	check(ActiveTarget);

	if (UEditorTransformProxy* EditorTransformProxy = Cast<UEditorTransformProxy>(ActiveTarget))
	{
		EditorTransformProxy->InputScaleDelta(InScaleDelta, InteractionAxisList);
		
		// Pull the scale directly from the transformed proxy.
		// The actual applied scale can be post-processed, making the delta not match the actual result.
		CurrentTransform = EditorTransformProxy->GetTransform();
	}
	else
	{
		UTransformGizmo::ApplyScaleDelta(InScaleDelta);
	}
}

bool UEditorTRSGizmo::OnClickPressRotateArc(
	const FInputDeviceRay& InPressPos, const FVector& InPlaneNormal,
	const FVector& InPlaneAxis1, const FVector& InPlaneAxis2,
	const EAxis::Type InAxis)
{
	using namespace UE::Editor::GizmoMath;

	constexpr bool bLogRotation = UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::bLogRotation;
	
	const FRay& Ray = InPressPos.WorldRay;

	// compute axis / view direction projection: is the rotation plane nearly perpendicular to the view plane?
	const FVector WorldOrigin = CurrentTransform.GetLocation();
	const FVector ViewDirection = GizmoViewContext->IsPerspectiveProjection() ?
		(WorldOrigin - GizmoViewContext->ViewLocation).GetSafeNormal() :
		GizmoViewContext->GetViewDirection();

	constexpr double DotThreshold = 0.2;
	const bool bAxisPerpendicularToView = FMath::Abs(FVector::DotProduct(InPlaneNormal, ViewDirection)) < DotThreshold;
	const bool bRayPerpendicularToAxis = FMath::IsNearlyZero(FVector::DotProduct(InPlaneNormal, Ray.Direction));

	// Can we project?
	const bool bCanProjectOnPlane = !bAxisPerpendicularToView && !bRayPerpendicularToAxis;

	FVector HitPoint = FVector::ZeroVector;
	double HitAngle = 0.0;

	const bool bDidProject = ComputeAngleInPlaneFromScreen(GizmoViewContext, InPressPos.ScreenPosition, InteractionPlane, HitPoint, HitAngle);
	if (bDidProject)
	{
		InteractionPlanarCurrPoint = InteractionPlanarStartPoint = HitPoint;
		InteractionCurrAngle = InteractionStartAngle = HitAngle;

		AlignedInteractionAngleOffset = 0.0; // No offset in this case

		// Update Debug
		if (GizmoLocals::DoDebugDraw())
		{
			DebugData.TransformStart.SetLocation(InteractionPlanarOrigin);
			DebugData.InteractionStart.SetLocation(HitPoint);
			DebugData.InteractionAngleStart = InteractionStartAngle;
			DebugData.InteractionAngleCurrent = InteractionCurrAngle;
			DebugData.InteractionRadius = FVector::Distance(DebugData.TransformStart.GetLocation(), DebugData.InteractionStart.GetLocation());
			DebugData.InteractionPlaneNormal = InPlaneNormal;
			DebugData.Test = HitPoint;
		}
	}

	// Pull or ScreenArc need to map Screen->World Aligned Plane
	if (DefaultRotateMode != EAxisRotateMode::Arc)
	{
		ComputeAngleInPlaneFromScreen(GizmoViewContext, InPressPos.ScreenPosition, AlignedInteractionPlane, HitPoint, HitAngle);

		AlignedInteractionAngleOffset = InteractionStartAngle - HitAngle;

		// Log StartAngle, InteractionStartAngle, AlignedInteractionAngleOffset
		UE_CLOG(bLogRotation, LogTransformGizmo, Verbose, TEXT("[%lli] StartAngle: %.1f | AlignedStartAngle: %.1f | Delta: %.1f"),
			GFrameCounter,
			FMath::RadiansToDegrees(InteractionStartAngle),
			FMath::RadiansToDegrees(HitAngle),
			FMath::RadiansToDegrees(AlignedInteractionAngleOffset));
	}

	InitializeInteractionSign();

	const FVector2D HitCoord = GizmoMath::ComputeCoordinatesInPlane(HitPoint, InteractionPlanarOrigin, InteractionPlanarNormal,
		InteractionPlanarAxisX, InteractionPlanarAxisY);

	InteractionPlanarCurrPoint2D = InteractionPlanarStartPoint2D = HitCoord;
	InteractionPlanarCurrPoint = InteractionPlanarStartPoint = HitPoint;
	InteractionCurrAngle = InteractionStartAngle;
	bInInteraction = true;

	// Update Debug
	if (GizmoLocals::DoDebugDraw())
	{
		DebugData.TransformStart.SetLocation(InteractionPlanarOrigin);
		DebugData.InteractionStart.SetLocation(HitPoint);
		DebugData.InteractionAngleStart = InteractionStartAngle;
		DebugData.InteractionAngleCurrent = InteractionCurrAngle;
		DebugData.InteractionRadius = FVector::Distance(DebugData.TransformStart.GetLocation(), DebugData.InteractionStart.GetLocation());
		DebugData.InteractionPlaneNormal = InteractionPlanarNormal;
	}

	return bCanProjectOnPlane;
}

double UEditorTRSGizmo::ComputeAxisRotateDeltaAngle(const FVector2D& InStartPos, const FInputDeviceRay& InDragPos)
{
	FVector2D DragDir = InDragPos.ScreenPosition - InStartPos;

	if (bTrySwitchingToNormalPull)
	{
		const double DotTangent = FVector2D::DotProduct(InteractionScreenAxisDirection, DragDir);
		const double DotNormal = FVector2D::DotProduct(NormalProjectionToRemove, DragDir);
		if (FMath::Abs(DotNormal) > FMath::Abs(DotTangent))
		{
			::Swap(NormalProjectionToRemove, InteractionScreenAxisDirection);
			::Swap(DebugData.DebugDirection, DebugData.DebugNormalRemoved);
			InteractionScreenAxisDirection *= FMath::Sign(DotTangent) * FMath::Sign(DotNormal);
		}
		bTrySwitchingToNormalPull = false;
	}

	const FVector2D DragDirToRemove = NormalProjectionToRemove * FVector2D::DotProduct(DragDir, NormalProjectionToRemove);
	DragDir -= DragDirToRemove;

	return FVector2D::DotProduct(InteractionScreenAxisDirection, DragDir) * Interaction.RotateInteraction.PullMultiplier;
}

void UEditorTRSGizmo::OnClickDragRotateAxis(const FInputDeviceRay& InDragPos)
{
	Profiler->BeginScoped(UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::DragRotateAxisName);
	
	UGizmoElementRotateAxis* Element = RotateAxisSetElement->GetAxisElement(EAxis::FromAxisList(InteractionAxisList));

	OnClickDragRotateAxisInternal(
		InDragPos,
		Element,
		[this](const double& InDeltaAngle, const double& InAngleSign, const FVector2d&, const FVector2d&)
		{
			FQuat Delta =  ComputeAxisRotateDelta(FMath::RadiansToDegrees(InDeltaAngle));

			if (InAngleSign < 0.0)
			{
				// Delta = Delta.Inverse();
			}

			return Delta;
		},
		[this](const double& InDeltaAngle, const double& InAngleSign)
		{
			return FQuat(AlignedInteractionPlanarNormal * InAngleSign, InDeltaAngle);
		});
}

void UEditorTRSGizmo::OnClickReleaseRotateAxis(const FInputDeviceRay& InReleasePos)
{
	// End element deltas
	{
		// Update Debug
		if (GizmoLocals::DoDebugDraw()
			&& GetDefault<UEditorTRSSettings>()->Debug.bFreezeDelta)
		{
			DebugData.LastHitDeltaParts.Reset();
		}
		
		auto EndRotateAxisDelta = [&](UGizmoElementRotateAxis* InElement)
		{
			if (InElement)
			{
				// Update Debug
				if (GizmoLocals::DoDebugDraw()
					&& GetDefault<UEditorTRSSettings>()->Debug.bFreezeDelta)
				{
					DebugData.LastHitDeltaParts.Emplace(LastHitPart);
				}
				else
				{
					InElement->EndDelta();
				}
			}
		};

		if (bGimbalRotationMode)
		{
			EndRotateAxisDelta(RotateXGimbalElement2);
			EndRotateAxisDelta(RotateYGimbalElement2);
			EndRotateAxisDelta(RotateZGimbalElement2);
		}
		else
		{
			EndRotateAxisDelta(RotateAxisSetElement->GetAxisElement(EAxis::X));
			EndRotateAxisDelta(RotateAxisSetElement->GetAxisElement(EAxis::Y));
			EndRotateAxisDelta(RotateAxisSetElement->GetAxisElement(EAxis::Z));
		}
	}

	bInInteraction = false;
	DebugData.bDebugRotate = false;
	bTrySwitchingToNormalPull = false;
}

void UEditorTRSGizmo::OnClickPressGimbalRotateAxis(const FInputDeviceRay& InPressPos)
{
	const int32 RotateID = GetRotateAxisIndexForPart(LastHitPart);
	if (!ensure(RotateID != INDEX_NONE))
	{
		bTrySwitchingToNormalPull = false;
		bInInteraction = false;
		return;
	}

	const EAxis::Type Axis = GetAxisForIndex(RotateID);	

	DebugData.bDebugRotate = true;

	// initialize pull data
	InteractionScreenAxisDirection = GetScreenGimbalRotateAxisDir(InPressPos);
	InteractionAxisDirection = GetGimbalRotationAxis(RotateID);
	InteractionAxisList = EAxisList::FromAxis(Axis, AxisDisplayInfo::GetAxisDisplayCoordinateSystem());
	InteractionScreenStartPos = InteractionScreenCurrPos = InPressPos.ScreenPosition;
	ViewToAlignedSign = FVector::OneVector;
	InteractionDelta = FVector::ZeroVector;
	AlignedInteractionAngleOffset = InteractionStartAngle = InteractionCurrAngle = 0.0;
	SetRotateMode(EAxisRotateMode::Pull);

	UGizmoElementRotateAxis* Element = RotateGimbalElement->GetAxisElement<UGizmoElementRotateAxis>(Axis);
	if (!Element)
	{
		return;
	}

	// Interaction Plane
	{
		// Capture the initial, axis-aligned plane
		const UE::Geometry::FFrame3d Plane = Element->MakePlane(CurrentTransform, GizmoViewContext, GetCoordinateSystem(), GetRotationContext());
		InitializeInteractionPlane(Plane);

		// Store aligned plane
		AlignedInteractionPlane = InteractionPlane;
		AlignedInteractionPlanarNormal = InteractionPlanarNormal;
		AlignedInteractionPlanarAxisX = InteractionPlanarAxisX;
		AlignedInteractionPlanarAxisY = InteractionPlanarAxisY;

		// If we're doing a screen-space arc, re-initialize the plane
		if (DefaultRotateMode == EAxisRotateMode::ScreenArc)
		{
			InitializeInteractionPlane(EAxisList::Screen);
		}
	}

	// initialize arc/mixed data
	const bool bRotatePull = bIndirectManipulation || DefaultRotateMode == EAxisRotateMode::Pull;

	// initialize plane intersection even if we're not in arc mode (for some other required visuals)
	const bool bCanRotateArc = OnClickPressRotateArc(InPressPos, AlignedInteractionPlanarNormal, InteractionPlanarAxisX, InteractionPlanarAxisY, Axis);
	if (!bRotatePull)
	{
		if (bCanRotateArc)
		{
			// Arc or ScreenArc
			SetRotateMode(DefaultRotateMode);
		}
	}

	// Begin element deltas
	if (Element)
	{
		BeginRotateAxisDelta(Element);
	}

	bTrySwitchingToNormalPull = bIndirectManipulation && RotateMode == EAxisRotateMode::Pull;

	bInInteraction = true;
	SetModeLastHitPart(EGizmoTransformMode::Rotate, LastHitPart);
}

void UEditorTRSGizmo::OnClickDragGimbalRotateAxis(const FInputDeviceRay& InDragPos)
{
	Profiler->BeginScoped(UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::DragGimbalRotateAxisName);
	
	UGizmoElementRotateAxis* Element = RotateGimbalElement->GetAxisElement<UGizmoElementRotateAxis>(EAxis::FromAxisList(InteractionAxisList));

	OnClickDragRotateAxisInternal(
		InDragPos,
		Element,
		[this](const double&, const double& InAngleSign, const FVector2d& InScreenPosStart, const FVector2d& InScreenPosEnd)
		{
			FQuat Delta = ComputeGimbalRotateDelta(InScreenPosStart, InScreenPosEnd);

			if (InAngleSign < 0.0)
			{
				Delta = Delta.Inverse();
			}

			return Delta;
		},
		[this](const double& InDeltaAngle, const double& InAngleSign)
		{
			const double DeltaAngle = FMath::RadiansToDegrees(InDeltaAngle);
			const FVector DeltaRot(
				InteractionAxisList == EAxisList::X ? DeltaAngle : 0.0,
				InteractionAxisList == EAxisList::Y ? DeltaAngle : 0.0,
				InteractionAxisList == EAxisList::Z ? -DeltaAngle : 0.0); // Only applicable to the Z-axis of gimbal rotation, for whatever reason

			static constexpr bool bUseUEHandyness = true;
			FQuat Delta = AnimationCore::QuatFromEuler(DeltaRot, GetRotationContext().RotationOrder, bUseUEHandyness);

			if (InAngleSign < 0.0)
			{
				Delta = Delta.Inverse();
			}

			return Delta;
		});
}

FQuat UEditorTRSGizmo::ComputeGimbalRotateDelta(const FVector2D& InStartPos, const FVector2D& InEndPos)
{
	FVector2D DragDir = InEndPos - InStartPos;

	if (bTrySwitchingToNormalPull)
	{
		const double DotTangent = FVector2D::DotProduct(InteractionScreenAxisDirection, DragDir);
		const double DotNormal = FVector2D::DotProduct(NormalProjectionToRemove, DragDir);
		if (FMath::Abs(DotNormal) > FMath::Abs(DotTangent))
		{
			::Swap(NormalProjectionToRemove, InteractionScreenAxisDirection);
			::Swap(DebugData.DebugDirection, DebugData.DebugNormalRemoved);
			InteractionScreenAxisDirection *= FMath::Sign(DotTangent) * FMath::Sign(DotNormal);
		}
		bTrySwitchingToNormalPull = false;
	}

	const FVector2D DragDirToRemove = NormalProjectionToRemove * FVector2D::DotProduct(DragDir, NormalProjectionToRemove);
	DragDir -= DragDirToRemove;

	const double Delta = FVector2D::DotProduct(InteractionScreenAxisDirection, DragDir) * Interaction.RotateInteraction.PullMultiplier;
	const FVector DeltaRot(
			InteractionAxisList == EAxisList::X ? Delta : 0.0,
			InteractionAxisList == EAxisList::Y ? Delta : 0.0,
			InteractionAxisList == EAxisList::Z ? Delta : 0.0);

	static constexpr bool bUseUEHandyness = true;
	return AnimationCore::QuatFromEuler(DeltaRot, GetRotationContext().RotationOrder, bUseUEHandyness);
}

FVector2D UEditorTRSGizmo::GetScreenRotateAxisDir2(const FInputDeviceRay& InPressPos)
{
	if (Interaction.RotateInteraction.Direction.IsSet())
	{
		FVector2D Direction = (Interaction.RotateInteraction.Direction.GetValue() * FVector2D(1, -1) * ViewToAlignedSign.X).GetSafeNormal();
		NormalProjectionToRemove = FVector2D::ZeroVector;
		return Direction;
	}

	static const TArray RotateIDs({	ETransformGizmoPartIdentifier::RotateXAxis,
									ETransformGizmoPartIdentifier::RotateYAxis,
									ETransformGizmoPartIdentifier::RotateZAxis,
									ETransformGizmoPartIdentifier::RotateScreenSpace});
	const int32 RotateID = RotateIDs.IndexOfByKey(LastHitPart);
	if (!ensure(RotateID != INDEX_NONE))
	{
		return FVector2D::ZeroVector;
	}

	// store world origin and axis
	static const TArray RotateAxis({FVector::XAxisVector, FVector::YAxisVector, -FVector::ZAxisVector});
	const FVector WorldAxis = RotateAxis.IsValidIndex(RotateID) ? GetWorldAxis(RotateAxis[RotateID]) : GizmoViewContext->GetViewDirection();

	// Don't account for ViewToAlignedSign here, this already does it
	return GetWorldToScreenRotateAxisDir(InPressPos, WorldAxis);
}

void UEditorTRSGizmo::OnClickPressScreenSpaceRotate(const FInputDeviceRay& InPressPos)
{
	check(GizmoViewContext);

	InteractionAxisList = EAxisList::Screen;

	if (const UGizmoElementRotateAxis* Element = RotateScreenSpaceElement2)
	{
		const UE::Geometry::FFrame3d Plane = Element->MakePlane(CurrentTransform, GizmoViewContext, GetCoordinateSystem());
		InitializeInteractionPlane(Plane);
	}

	bTrySwitchingToNormalPull = false;
	bInInteraction = false;
	DebugData.bDebugRotate = false;
	ViewToAlignedSign = FVector::OneVector;
	AlignedInteractionAngleOffset = 0.0;

	// Always perform ray/plane intersection
	FVector::FReal HitDepth;
	FVector HitPoint = FVector::ZeroVector;
	if (GetRayParamIntersectionWithInteractionPlane(InPressPos, HitDepth))
	{
		HitPoint = InPressPos.WorldRay.Origin + InPressPos.WorldRay.Direction * HitDepth;

		InteractionStartAngle = GizmoMath::ComputeAngleInPlane(HitPoint,
			InteractionPlanarOrigin, InteractionPlanarNormal, InteractionPlanarAxisX, InteractionPlanarAxisY);

		InteractionPlanarCurrPoint = InteractionPlanarStartPoint = HitPoint;
		InteractionCurrAngle = InteractionStartAngle;
	}

	if (bIndirectManipulation)
	{
		InteractionScreenAxisDirection = GetScreenRotateAxisDir2(InPressPos);
		InteractionScreenStartPos = InteractionScreenCurrPos = InPressPos.ScreenPosition;
		bTrySwitchingToNormalPull = true;
		DebugData.bDebugRotate = true;
	}

	// Update Debug
	if (GizmoLocals::DoDebugDraw())
	{
		DebugData.InteractionStart.SetLocation(HitPoint);
		DebugData.InteractionAngleStart = InteractionStartAngle;
		DebugData.InteractionAngleCurrent = InteractionCurrAngle;
		DebugData.InteractionPlaneNormal = InteractionPlanarNormal;
		DebugData.InteractionRadius = FVector::Distance(DebugData.TransformStart.GetLocation(), DebugData.InteractionCurrent.GetLocation());
	}

	if (RotateScreenSpaceElement2)
	{
		BeginRotateAxisDelta(RotateScreenSpaceElement2);
	}

	bInInteraction = true;

	SetModeLastHitPart(EGizmoTransformMode::Rotate, LastHitPart);
}

void UEditorTRSGizmo::OnClickDragScreenSpaceRotate(const FInputDeviceRay& InDragPos)
{
	Profiler->BeginScoped(UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::DragRotateScreenName);
	
	check(GizmoViewContext);

	const double PreviousAngle = InteractionCurrAngle;
	const FVector2D PreviousScreenPos = InteractionScreenCurrPos;

	// Always perform ray/plane intersection
	bool bHitPlane = false;
	FVector::FReal HitDepth;
	FVector HitPoint = FVector::ZeroVector;
	double HitAngle = 0.0;
	if (GetRayParamIntersectionWithInteractionPlane(InDragPos, HitDepth))
	{
		HitPoint = InDragPos.WorldRay.Origin + InDragPos.WorldRay.Direction * HitDepth;

		HitAngle = GizmoMath::ComputeAngleInPlane(
			HitPoint,
			InteractionPlanarOrigin,
			InteractionPlanarNormal,
			InteractionPlanarAxisX,
			InteractionPlanarAxisY);

		// Correct to avoid wrapping etc.
		HitAngle = PreviousAngle + FMath::FindDeltaAngleRadians(PreviousAngle, HitAngle);

		InteractionPlanarCurrPoint = HitPoint;
		InteractionCurrAngle = HitAngle;

		bHitPlane = true;
	}

	if (bIndirectManipulation)
	{
		FVector2D DragDir = InDragPos.ScreenPosition - PreviousScreenPos;
	
		if (bTrySwitchingToNormalPull)
		{
			const double DotTangent = FVector2D::DotProduct(InteractionScreenAxisDirection, DragDir);
			const double DotNormal = FVector2D::DotProduct(NormalProjectionToRemove, DragDir);
			if (FMath::Abs(DotNormal) > FMath::Abs(DotTangent))
			{
				::Swap(NormalProjectionToRemove, InteractionScreenAxisDirection);
				::Swap(DebugData.DebugDirection, DebugData.DebugNormalRemoved);
				InteractionScreenAxisDirection *= FMath::Sign(DotTangent) * FMath::Sign(DotNormal);
			}
			bTrySwitchingToNormalPull = false;
		}
	
		const FVector2D DragDirToRemove = NormalProjectionToRemove * FVector2D::DotProduct(DragDir, NormalProjectionToRemove);
		DragDir -= DragDirToRemove;

		double DeltaAngle = FMath::DegreesToRadians(FVector2D::DotProduct(InteractionScreenAxisDirection, DragDir));
		SnapRotateAngleDelta(DeltaAngle, EAxisList::X); // Only snapping a single angle, so axis list doesn't matter

		// Reapply the (potentially) snapped delta angle
		HitAngle = PreviousAngle + DeltaAngle;

		const FQuat Delta(InteractionPlanarNormal, DeltaAngle);
		ApplyRotateDelta(Delta);

		InteractionCurrAngle = HitAngle;
		InteractionScreenCurrPos = FMath::IsNearlyZero(DeltaAngle) ? PreviousScreenPos : InDragPos.ScreenPosition;
	}
	else
	{
		if (bHitPlane)
		{
			InteractionScreenCurrPos = InDragPos.ScreenPosition;

			double HitAngleDelta = FMath::FindDeltaAngleRadians(PreviousAngle, HitAngle);
			SnapRotateAngleDelta(HitAngleDelta, EAxisList::X); // Only snapping a single angle, so axis list doesn't matter

			// Reapply the (potentially) snapped delta angle
			HitAngle = PreviousAngle + HitAngleDelta;

			const FQuat Delta = FQuat(InteractionPlanarNormal, HitAngleDelta);
			ApplyRotateDelta(Delta);

			InteractionCurrAngle = HitAngle;

			// Update Debug
			if (GizmoLocals::DoDebugDraw())
			{
				//DebugData.TransformStart.SetLocation(HitPoint);
				DebugData.InteractionCurrent.SetLocation(HitPoint);
				DebugData.InteractionAngleCurrent += FMath::FindDeltaAngleRadians(DebugData.InteractionAngleCurrent, HitAngle);
				DebugData.InteractionRadius = FVector::Distance(DebugData.TransformStart.GetLocation(), DebugData.InteractionCurrent.GetLocation());
			}
		}
	}

	if (RotateScreenSpaceElement2)
	{
		UGizmoElementRotateAxis::FDeltaParameters DeltaParameters;
		DeltaParameters.Transform = GetActiveTransform();
		DeltaParameters.Angle = InteractionCurrAngle;
		DeltaParameters.CursorLocation = InteractionPlanarCurrPoint;
		DeltaParameters.CursorLocation2D = InteractionPlanarCurrPoint2D;

		RotateScreenSpaceElement2->UpdateDelta(DeltaParameters);
	}
}

void UEditorTRSGizmo::OnClickReleaseScreenSpaceRotate(const FInputDeviceRay& InReleasePos)
{
	if (RotateScreenSpaceElement2)
	{
		// Update Debug
		if (GizmoLocals::DoDebugDraw()
			&& GetDefault<UEditorTRSSettings>()->Debug.bFreezeDelta)
		{
			DebugData.LastHitDeltaParts.Reset();
			DebugData.LastHitDeltaParts.Emplace(LastHitPart);
		}
		else
		{
			RotateScreenSpaceElement2->EndDelta();
		}
	}

	bInInteraction = false;
	DebugData.bDebugRotate = false;
	bTrySwitchingToNormalPull = false;
}

// @todo: Temporary to avoid naming clash, re-merge later
namespace ArcBallLocals2
{
	/* See Holroyd's implementation that mixes a sphere + and hyperbola to avoid popping
	 * Knud Henriksen, Jon Sporring, and Kasper Hornbaek, “Virtual trackballs revisited”,
	 * IEEE Transactions on Visualization and Computer Graphics, vol. 10, no. 2, pp. 206–216, 2004.
	 */
	bool GetSphereAndHyperbolicProjection(
		const FVector& SphereOrigin,
		const double SphereRadius,
		const FVector& RayOrigin,
		const FVector& RayDirection,
		const UGizmoViewContext& ViewContext,
		FVector& OutProjection)
	{
		const FVector CircleNormal = -ViewContext.GetViewDirection();
		
		// if ray is parallel to circle, no hit
		if (FMath::IsNearlyZero(FVector::DotProduct(CircleNormal, RayDirection)))
		{
			return false;
		}

		const FPlane Plane(SphereOrigin, CircleNormal);
		const double Param = FMath::RayPlaneIntersectionParam(RayOrigin, RayDirection, Plane);

		if (Param < 0)
		{
			return false;
		}

		const FVector HitPoint = RayOrigin + RayDirection * Param;
		FVector Offset = HitPoint - SphereOrigin;

		// switch to screen space
		FVector OffsetProjection = ViewContext.ViewMatrices.GetInvViewMatrix().InverseTransformVector(Offset);

		const double OffsetSquared = Offset.SizeSquared();
		const double CircleRadiusSquared = SphereRadius * SphereRadius;
		
		OffsetProjection.Z = (OffsetSquared <= CircleRadiusSquared * 0.5) ?
			-FMath::Sqrt(CircleRadiusSquared - OffsetSquared) : // spherical projection
			-CircleRadiusSquared * 0.5 / Offset.Length(); // hyperbolic projection

		// switch back to world space
		Offset = ViewContext.ViewMatrices.GetInvViewMatrix().TransformVector(OffsetProjection);
		OutProjection = SphereOrigin + Offset;
		
		return true;
	}
}

void UEditorTRSGizmo::OnClickPressArcBallRotate(const FInputDeviceRay& PressPos)
{
	if (!CanInteractWithPart(ETransformGizmoPartIdentifier::RotateArcball))
	{
		// arc ball rotation is disabled in gimbal mode but is still rendered to ease the visualization 
		SetModeLastHitPart(EGizmoTransformMode::Rotate, LastHitPart);
		bInInteraction = false;
		return;
	}
	
	check(GizmoViewContext);
	
	const FVector& RayOrigin = PressPos.WorldRay.Origin;
	const FVector& RayDir = PressPos.WorldRay.Direction;
	const double SphereRadius = GetWorldRadius(Style.RotateStyle.ArcballStyle.Radius * Style.AxisSizeMultiplier);

	StartRotation = CurrentRotation = CurrentTransform.GetRotation();
	InteractionPlanarOrigin = CurrentTransform.GetLocation();
	InteractionPlanarNormal = -GizmoViewContext->GetViewDirection();
	InteractionPlanarAxisX = GizmoViewContext->GetViewUp();
	InteractionPlanarAxisY = GizmoViewContext->GetViewRight();
	InteractionAxisList = EAxisList::XYZ;

	auto NeedsInteraction = [&]()
	{
		const bool bIntersect = IntersectionUtil::RaySphereTest(RayOrigin, RayDir, InteractionPlanarOrigin, SphereRadius);
		if (bIntersect)
		{
			return true;
		}
		
		if (bIndirectManipulation)
		{
			// change the arc ball center in indirect manipulation if we didn't hit the sphere
			FVector::FReal HitDepth;
			if (GetRayParamIntersectionWithInteractionPlane(PressPos, HitDepth))
			{
				InteractionPlanarOrigin = PressPos.WorldRay.Origin + PressPos.WorldRay.Direction * HitDepth;
				return true;
			}
		}
		
		return false;
	};

	if (NeedsInteraction())
	{
		// project on sphere
		ArcBallLocals2::GetSphereAndHyperbolicProjection(
			InteractionPlanarOrigin, SphereRadius, RayOrigin, RayDir, *GizmoViewContext,
			InteractionArcBallStartPoint);

		// Update Debug
		if (GizmoLocals::DoDebugDraw())
		{
			DebugData.TransformStart.SetLocation(InteractionPlanarOrigin);
			DebugData.InteractionStart.SetLocation(InteractionArcBallStartPoint);
			DebugData.InteractionCurrent.SetLocation(InteractionArcBallStartPoint);
			DebugData.InteractionPlaneNormal = InteractionPlanarNormal;
			DebugData.InteractionRadius = FVector::Distance(DebugData.TransformStart.GetLocation(), DebugData.InteractionCurrent.GetLocation());
		}
	
		bInInteraction = true;
	
		SetModeLastHitPart(EGizmoTransformMode::Rotate, LastHitPart);
	}
}

void UEditorTRSGizmo::OnClickDragArcBallRotate(const FInputDeviceRay& DragPos)
{
	Profiler->BeginScoped(UE::Editor::InteractiveToolsFramework::Private::TransformGizmoLocals::DragRotateArcBallName);
	
	const FVector& RayOrigin = DragPos.WorldRay.Origin;
	const FVector& RayDir = DragPos.WorldRay.Direction;		
	const float SphereRadius = GetWorldRadius(Style.RotateStyle.ArcballStyle.Radius * Style.AxisSizeMultiplier);

	// compute projection
	ArcBallLocals2::GetSphereAndHyperbolicProjection(
		InteractionPlanarOrigin, SphereRadius, RayOrigin, RayDir, *GizmoViewContext,
		InteractionArcBallCurrPoint);

	if ((InteractionArcBallCurrPoint-InteractionArcBallStartPoint).Length() <= 0.0)
	{
		return;
	}

	// compute rotation
	const FVector Axis1 = (InteractionArcBallCurrPoint - InteractionPlanarOrigin).GetSafeNormal();
	const FVector Axis0 = (InteractionArcBallStartPoint - InteractionPlanarOrigin).GetSafeNormal();
	
	const FQuat DeltaQ = FQuat::FindBetweenNormals(Axis0, Axis1);
	
	// apply rotation
	const FQuat FinalRotation = DeltaQ * StartRotation;
	const FQuat InvCurrentRot = CurrentRotation.Inverse();
	
	FQuat DeltaRot = (FinalRotation * InvCurrentRot).GetNormalized();
	if (!DeltaRot.IsIdentity())
	{
		SnapRotateDelta(DeltaRot, InteractionAxisList);
		ApplyRotateDelta(DeltaRot);
		CurrentRotation = DeltaRot * CurrentRotation; 
	}

	// Update Debug
	if (GizmoLocals::DoDebugDraw())
	{
		DebugData.InteractionCurrent.SetLocation(InteractionArcBallCurrPoint);
		DebugData.InteractionRadius = FVector::Distance(DebugData.TransformStart.GetLocation(), DebugData.InteractionCurrent.GetLocation());
		DebugData.InteractionPlaneNormal = FVector::CrossProduct(Axis1, Axis0);
	}
}

void UEditorTRSGizmo::ApplyTranslate(const FVector& InTranslate)
{
	ApplyTranslateDelta(InTranslate - CurrentTransform.GetLocation());
}

void UEditorTRSGizmo::FGizmoElementInteraction::FPartSet::ForEachPart(const TFunctionRef<void(const ETransformGizmoPartIdentifier)>& InFunc)
{
	for (const ETransformGizmoPartIdentifier PartId : Parts)
	{
		InFunc(PartId);
	}

	if (PartRange.IsSet())
	{
		FGizmoElementInteraction::FPartSet::FPartRange Range = PartRange.GetValue();
		if (Range.Exclude.IsSet())
		{
			const ETransformGizmoPartIdentifier PartToExcludeFromRange = Range.Exclude.GetValue();
			for (const ETransformGizmoPartIdentifier PartId : TEnumRange<ETransformGizmoPartIdentifier>(Range.Start, Range.End))
			{
				if (PartId == PartToExcludeFromRange)
				{
					continue;
				}

				InFunc(PartId);
			}
		}
		else
		{
			for (const ETransformGizmoPartIdentifier PartId : TEnumRange<ETransformGizmoPartIdentifier>(Range.Start, Range.End))
			{
				InFunc(PartId);
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
