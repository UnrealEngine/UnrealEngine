// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Shadows/ShadowDebugDump.h"
#include "ShowFlags/EditorShowFlags.h"

#if UE_SHADOW_DEBUG_DUMP

#include "Algo/AllOf.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "SceneRendering.h"
#include "ScenePrivate.h"
#include "ShadowRendering.h"
#include "Shadows/LightPrimitivePairSceneExtension.h"
#include "Shadows/ShadowRasterView.h"
#include "VirtualShadowMaps/VirtualShadowMapClipmap.h"

DEFINE_LOG_CATEGORY_STATIC(LogShadowDebugDump, Log, All);

namespace UE::Shadow::Debug
{
	/** Render thread only: the armed label, and the frame whose renderers write it. */
	struct FDumpState
	{
		/** Armed by the console command; the frame after the one that armed it is dumped, so every renderer of that frame is included. */
		FString ArmedLabel;
		uint32 ArmedOnFrame = 0;

		FString ActiveLabel;
		uint32 ActiveFrame = 0;
		int32 NextRendererIndex = 0;
	};

	static FDumpState GDumpState;

	static void ArmDump(const TArray<FString>& Args)
	{
		FString Label = FString::Join(Args, TEXT("_"));
		// Labels name a directory under Saved/ShadowDumps; '/' keeps nested groups (map/station/checkpoint).
		for (TCHAR& Character : Label)
		{
			if (!FChar::IsAlnum(Character) && Character != TEXT('_') && Character != TEXT('-') && Character != TEXT('/') && Character != TEXT('.'))
			{
				Character = TEXT('_');
			}
		}
		// Components made of dots ('.', '..') would name Saved/ShadowDumps or a directory above it, which the dump deletes before writing.
		TArray<FString> Components;
		Label.ParseIntoArray(Components, TEXT("/"));
		Components.RemoveAll([](const FString& Component)
		{
			return Algo::AllOf(Component, [](TCHAR Character) { return Character == TEXT('.'); });
		});
		Label = Components.IsEmpty() ? FString::Printf(TEXT("Frame%llu"), GFrameCounter) : FString::Join(Components, TEXT("/"));

		ENQUEUE_RENDER_COMMAND(ArmShadowDebugDump)([Label](FRHICommandListImmediate&)
		{
			GDumpState.ArmedLabel = Label;
			GDumpState.ArmedOnFrame = GFrameNumberRenderThread;
		});
	}

	static FAutoConsoleCommand GShadowDebugDumpCommand(
		TEXT("r.Shadow.Debug.Dump"),
		TEXT("Writes, for every renderer of the next frame, the shadow request list (every FProjectedShadowInfo in AllProjectedShadows; occluded per-object shadows are only occlusion queried and are not listed), the sorted shadow depth mesh draw commands, the shadow view uniform buffer fields and the scene's light-primitive relation to Saved/ShadowDumps/<Label>/R<RendererIndex>.{Requests,MeshDrawCommands,ViewUniformBuffer,Relation}.txt, replacing the label's earlier dump. Argument: label (default Frame<N>)."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&ArmDump));

	static const TCHAR* GetLightTypeName(uint8 LightType)
	{
		switch (LightType)
		{
		case LightType_Directional: return TEXT("Directional");
		case LightType_Point: return TEXT("Point");
		case LightType_Spot: return TEXT("Spot");
		case LightType_Rect: return TEXT("Rect");
		default: return TEXT("Unknown");
		}
	}

	static const TCHAR* GetCacheModeName(EShadowDepthCacheMode CacheMode)
	{
		switch (CacheMode)
		{
		case SDCM_MovablePrimitivesOnly: return TEXT("MovablePrimitivesOnly");
		case SDCM_StaticPrimitivesOnly: return TEXT("StaticPrimitivesOnly");
		case SDCM_CSMScrolling: return TEXT("CSMScrolling");
		case SDCM_Uncached: return TEXT("Uncached");
		default: return TEXT("Unknown");
		}
	}

	/** The shadow's kind, from the flags that select its setup path (the first matching row wins). */
	static const TCHAR* GetShadowKindName(const FProjectedShadowInfo& Shadow)
	{
		if (Shadow.bRayTracedDistanceField)
		{
			return TEXT("DistanceField");
		}
		if (Shadow.bCapsuleShadow)
		{
			return TEXT("Capsule");
		}
		if (Shadow.bTranslucentShadow)
		{
			return TEXT("TranslucentSelfShadow");
		}
		if (Shadow.bPreShadow)
		{
			return TEXT("Preshadow");
		}
		if (!Shadow.bWholeSceneShadow)
		{
			return Shadow.bSelfShadowOnly ? TEXT("PerObjectSelfShadowOnly") : TEXT("PerObject");
		}
		if (Shadow.VirtualShadowMapClipmap.IsValid())
		{
			return Shadow.VirtualShadowMapClipmap->IsFirstPersonShadow() ? TEXT("VirtualClipmapFirstPerson") : TEXT("VirtualClipmap");
		}
		if (Shadow.HasVirtualShadowMap())
		{
			return TEXT("VirtualLocal");
		}
		if (Shadow.bDirectionalLight)
		{
			return Shadow.CascadeSettings.bFarShadowCascade ? TEXT("FarCascade") : TEXT("Cascade");
		}
		if (Shadow.bOnePassPointLightShadow)
		{
			return TEXT("PointCube");
		}
		return TEXT("WholeSceneLocal");
	}

	static FString GetPrimitiveName(const FPrimitiveSceneInfo* PrimitiveSceneInfo)
	{
		if (!PrimitiveSceneInfo || !PrimitiveSceneInfo->Proxy)
		{
			return TEXT("None");
		}
		return FString::Printf(TEXT("%s.%s"), *PrimitiveSceneInfo->Proxy->GetOwnerName().ToString(), *PrimitiveSceneInfo->Proxy->GetResourceName().ToString());
	}

	/**
	 * Identifies the shadow across runs and across the legacy and new paths: no pointers, ids or allocation order. Lights and subjects are
	 * named by their owner (one light per actor in the stations); view-dependent shadows (cascades, clipmaps) carry the index of their
	 * view, so split screen views do not collide. Keys that still collide get an ordinal (see DumpRendererShadows).
	 */
	static FString GetShadowKey(const FProjectedShadowInfo& Shadow)
	{
		const FLightSceneProxy& Light = *Shadow.GetLightSceneInfo().Proxy;
		return FString::Printf(TEXT("%s|%s|%s%s|View%d|Split%d|%s|%s"),
			*Light.GetOwnerNameOrLabel(),
			GetLightTypeName(Light.GetLightType()),
			GetShadowKindName(Shadow),
			// The dynamic-only pass of a cascade (r.Shadow.CSMShadowDepthReuse.SeparateDynamic) shares everything else with its static pass.
			Shadow.bIsDynamicOnly ? TEXT("DynamicOnly") : TEXT(""),
			Shadow.DependentView ? Shadow.DependentView->SceneRendererPrimaryViewId : INDEX_NONE,
			Shadow.CascadeSettings.ShadowSplitIndex,
			GetCacheModeName(Shadow.CacheMode),
			*GetPrimitiveName(Shadow.GetParentSceneInfo()));
	}

	static bool IsLessCaseSensitive(const FString& A, const FString& B)
	{
		return A.Compare(B, ESearchCase::CaseSensitive) < 0;
	}

	static void AppendFlag(FString& Out, bool bSet, const TCHAR* Name)
	{
		if (bSet)
		{
			Out += Out.IsEmpty() ? TEXT("") : TEXT("|");
			Out += Name;
		}
	}

	static FString GetShadowFlags(const FProjectedShadowInfo& Shadow)
	{
		FString Flags;
		AppendFlag(Flags, Shadow.bWholeSceneShadow, TEXT("WholeScene"));
		AppendFlag(Flags, Shadow.bDirectionalLight, TEXT("Directional"));
		AppendFlag(Flags, Shadow.bOnePassPointLightShadow, TEXT("OnePassPoint"));
		AppendFlag(Flags, Shadow.bPreShadow, TEXT("PreShadow"));
		AppendFlag(Flags, Shadow.bSelfShadowOnly, TEXT("SelfShadowOnly"));
		AppendFlag(Flags, Shadow.bPerObjectOpaqueShadow, TEXT("PerObjectOpaque"));
		AppendFlag(Flags, Shadow.bTranslucentShadow, TEXT("Translucent"));
		AppendFlag(Flags, Shadow.bRayTracedDistanceField, TEXT("RayTracedDistanceField"));
		AppendFlag(Flags, Shadow.bCapsuleShadow, TEXT("Capsule"));
		AppendFlag(Flags, Shadow.bTransmission, TEXT("Transmission"));
		AppendFlag(Flags, Shadow.bHairStrandsDeepShadow, TEXT("HairStrandsDeepShadow"));
		AppendFlag(Flags, Shadow.bVolumetricShadow, TEXT("Volumetric"));
		AppendFlag(Flags, Shadow.bVSM, TEXT("VSMFlag"));
		AppendFlag(Flags, Shadow.HasVirtualShadowMap(), TEXT("VirtualShadowMap"));
		AppendFlag(Flags, Shadow.bShouldRenderVSM, TEXT("ShouldRenderVSM"));
		AppendFlag(Flags, Shadow.bNaniteGeometry, TEXT("NaniteGeometry"));
		AppendFlag(Flags, Shadow.bContainsNaniteSubjects, TEXT("ContainsNaniteSubjects"));
		AppendFlag(Flags, Shadow.bIsDynamicOnly, TEXT("DynamicOnly"));
		AppendFlag(Flags, Shadow.bAllocated, TEXT("Allocated"));
		AppendFlag(Flags, Shadow.bAllocatedInPreshadowCache, TEXT("AllocatedInPreshadowCache"));
		AppendFlag(Flags, Shadow.bRendered, TEXT("Rendered"));
		AppendFlag(Flags, Shadow.bDepthsCached, TEXT("DepthsCached"));
		AppendFlag(Flags, Shadow.bCSMDepthReusedThisFrame, TEXT("CSMDepthReusedThisFrame"));
		AppendFlag(Flags, Shadow.bCSMCastersDeferred, TEXT("CSMCastersDeferred"));
		return Flags.IsEmpty() ? FString(TEXT("None")) : Flags;
	}

	static FString FormatMatrix(const FMatrix& Matrix)
	{
		FString Out;
		for (int32 Row = 0; Row < 4; ++Row)
		{
			Out += FString::Printf(TEXT("%s[%.5g %.5g %.5g %.5g]"), Row ? TEXT(" ") : TEXT(""), Matrix.M[Row][0], Matrix.M[Row][1], Matrix.M[Row][2], Matrix.M[Row][3]);
		}
		return Out;
	}

	static void AppendRendererHeader(FString& Out, const FSceneRenderer& Renderer, int32 RendererIndex)
	{
		FString FeatureLevelName;
		GetFeatureLevelName(Renderer.FeatureLevel, FeatureLevelName);
		const UWorld* World = Renderer.Scene ? Renderer.Scene->GetWorld() : nullptr;
		Out += FString::Printf(TEXT("Renderer=R%d World=%s FeatureLevel=%s ShadingPath=%s Views=%d\n"), RendererIndex, World ? *World->GetName() : TEXT("None"),
			*FeatureLevelName, GetFeatureLevelShadingPath(Renderer.FeatureLevel) == EShadingPath::Mobile ? TEXT("Mobile") : TEXT("Deferred"), Renderer.Views.Num());
		for (int32 ViewIndex = 0; ViewIndex < Renderer.Views.Num(); ++ViewIndex)
		{
			const FViewInfo& View = Renderer.Views[ViewIndex];
			Out += FString::Printf(TEXT("View%d Rect=(%d,%d)-(%d,%d) SceneCapture=%d ReflectionCapture=%d PlanarReflection=%d StereoPass=%d\n"), ViewIndex,
				View.ViewRect.Min.X, View.ViewRect.Min.Y, View.ViewRect.Max.X, View.ViewRect.Max.Y,
				View.bIsSceneCapture, View.bIsReflectionCapture, View.bIsPlanarReflection, int32(View.StereoPass));
		}
	}

	static void AppendShadowRequest(FString& Out, const FString& Key, const FProjectedShadowInfo& Shadow)
	{
		const FLightSceneProxy& Light = *Shadow.GetLightSceneInfo().Proxy;
		const FShadowCascadeSettings& Cascade = Shadow.CascadeSettings;
		Out += FString::Printf(TEXT("[Shadow] %s\n"), *Key);
		Out += FString::Printf(TEXT("  Light=%s Type=%s Movable=%d StaticShadowing=%d\n"), *Light.GetOwnerNameOrLabel(), GetLightTypeName(Light.GetLightType()), Light.IsMovable(), Light.HasStaticShadowing());
		Out += FString::Printf(TEXT("  Kind=%s DepthType=%d Flags=%s\n"), GetShadowKindName(Shadow), int32(Shadow.GetShadowDepthType()), *GetShadowFlags(Shadow));
		Out += FString::Printf(TEXT("  CacheMode=%s Subject=%s\n"), GetCacheModeName(Shadow.CacheMode), *GetPrimitiveName(Shadow.GetParentSceneInfo()));
		Out += FString::Printf(TEXT("  Resolution=%ux%u Border=%u Atlas=(%u,%u) MaxScreenPercent=%.5g\n"), Shadow.ResolutionX, Shadow.ResolutionY, Shadow.BorderSize, Shadow.X, Shadow.Y, Shadow.MaxScreenPercent);
		Out += FString::Printf(TEXT("  Cascade Split=%d Near=%.5g Far=%.5g NearFade=%.5g FarFade=%.5g FadeOffset=%.5g FadeLength=%.5g Far=%d BiasDistribution=%.5g\n"),
			Cascade.ShadowSplitIndex, Cascade.SplitNear, Cascade.SplitFar, Cascade.SplitNearFadeRegion, Cascade.SplitFarFadeRegion, Cascade.FadePlaneOffset, Cascade.FadePlaneLength,
			Cascade.bFarShadowCascade, Cascade.CascadeBiasDistribution);
		// Members the constructor leaves uninitialized (ShadowSetup.cpp FProjectedShadowInfo::FProjectedShadowInfo) print only where the
		// shadow's setup writes them, so garbage never reaches a parity diff: clipmaps (SetupClipmapProjection) write no pre-subject depth,
		// inverse subject depth or max slope bias, and only CSM scrolling caches write the scrolling offset.
		const bool bIsClipmap = Shadow.VirtualShadowMapClipmap.IsValid();
		Out += FString::Printf(TEXT("  Depth MaxSubjectZ=%.5g MinSubjectZ=%.5g MinPreSubjectZ=%s InvMaxSubjectDepth=%s Bounds=(%.5g,%.5g,%.5g r%.5g)\n"),
			Shadow.MaxSubjectZ, Shadow.MinSubjectZ, bIsClipmap ? TEXT("unset") : *FString::Printf(TEXT("%.5g"), Shadow.MinPreSubjectZ),
			bIsClipmap ? TEXT("unset") : *FString::Printf(TEXT("%.5g"), Shadow.InvMaxSubjectDepth), Shadow.ShadowBounds.Center.X, Shadow.ShadowBounds.Center.Y,
			Shadow.ShadowBounds.Center.Z, Shadow.ShadowBounds.W);
		Out += FString::Printf(TEXT("  Bias Depth=%.5g Slope=%.5g MaxSlope=%s CSMReuseIndex=%d CSMScrollingZOffset=%s\n"),
			Shadow.GetShaderDepthBias(), Shadow.GetShaderSlopeDepthBias(), bIsClipmap ? TEXT("unset") : *FString::Printf(TEXT("%.5g"), Shadow.GetShaderMaxSlopeDepthBias()),
			Shadow.CSMShadowDepthReuseIndex, Shadow.CacheMode == SDCM_CSMScrolling ? *FString::Printf(TEXT("%.5g"), Shadow.CSMScrollingZOffset) : TEXT("unset"));
		Out += FString::Printf(TEXT("  PreShadowTranslation=(%.5g,%.5g,%.5g)\n"), Shadow.PreShadowTranslation.X, Shadow.PreShadowTranslation.Y, Shadow.PreShadowTranslation.Z);
		Out += FString::Printf(TEXT("  TranslatedWorldToView=%s\n"), *FormatMatrix(Shadow.TranslatedWorldToView));
		Out += FString::Printf(TEXT("  ViewToClipInner=%s\n"), *FormatMatrix(Shadow.ViewToClipInner));
		Out += FString::Printf(TEXT("  ViewToClipOuter=%s\n"), *FormatMatrix(Shadow.ViewToClipOuter));
	}

	/**
	 * One line per visible command; the lines are sorted, because the pass order follows state buckets and pointers that vary per run.
	 * Lines is scratch storage reused across shadows. The dump exists where MESH_DRAW_COMMAND_DEBUG_DATA does (both off in Shipping and Test).
	 */
	static void AppendMeshDrawCommands(FString& Out, const FString& Key, const FScene* Scene, FProjectedShadowInfo& Shadow, TArray<FString>& Lines)
	{
		static_assert(MESH_DRAW_COMMAND_DEBUG_DATA, "The mesh draw command dump reads the commands' debug data.");
		const FMeshCommandOneFrameArray& Commands = Shadow.GetShadowDepthPass().GetMeshDrawCommands();
		Lines.Reset(Commands.Num());
		for (const FVisibleMeshDrawCommand& Visible : Commands)
		{
			const FMeshDrawCommand& Command = *Visible.MeshDrawCommand;
			const FMeshDrawCommandDebugData& DebugData = Command.GetDebugData();
			const TCHAR* VertexShaderName = DebugData.VertexShader.IsValid() ? DebugData.VertexShader.GetType()->GetName() : TEXT("None");
			const FVertexFactoryType* VertexFactoryType = DebugData.VertexShader.IsValid() ? DebugData.VertexShader.GetVertexFactoryType() : nullptr;
			const TCHAR* VertexFactoryName = VertexFactoryType ? VertexFactoryType->GetName() : TEXT("None");
			const TCHAR* PixelShaderName = DebugData.PixelShader.IsValid() ? DebugData.PixelShader.GetType()->GetName() : TEXT("None");
			// The scene primitive tells apart casters that share a mesh; dynamic commands of a scene primitive carry its id too.
			const FPrimitiveSceneInfo* PrimitiveSceneInfo = Scene ? Scene->GetPrimitiveSceneInfo(Visible.PrimitiveIdInfo.ScenePrimitiveId) : nullptr;
			// Indexed draws use the vertex range, indirect draws the arguments (the two share storage); the buffer pointer differs per run.
			const bool bIndirect = Command.NumPrimitives == 0;
			FString Line = FString::Printf(TEXT("  %s Primitive=%s Material=%s LOD=%d Segment=%d VS=%s VF=%s PS=%s FirstIndex=%u Primitives=%u Instances=%u BaseVertex=%u Vertices=%u IndirectOffset=%u Topology=%d Fill=%d Cull=%d StencilRef=%u Flags=%u")
				, *DebugData.ResourceName.ToString(), *GetPrimitiveName(PrimitiveSceneInfo), *DebugData.MaterialRenderProxyName, DebugData.LODIndex, DebugData.SegmentIndex, VertexShaderName, VertexFactoryName, PixelShaderName,
				Command.FirstIndex, Command.NumPrimitives, Command.NumInstances, bIndirect ? 0u : Command.VertexParams.BaseVertexIndex, bIndirect ? 0u : Command.VertexParams.NumVertices,
				bIndirect ? Command.IndirectArgs.Offset : 0u, int32(Command.PrimitiveType), int32(Visible.MeshFillMode), int32(Visible.MeshCullMode), uint32(Command.StencilRef), uint32(Visible.Flags));
			// Instance selection. The dynamic mesh bounds index is a per-frame allocation, so only whether there is one prints.
			Line += FString::Printf(TEXT(" CullingPayload=%u DynamicBounds=%d CullingFlags=%u Runs=%d"), Visible.CullingPayload.PackedData,
				Visible.CullingPayload.DynamicMeshBoundsIndex != INDEX_NONE, uint32(Visible.CullingPayloadFlags), Visible.NumRuns);
			// Runs print in their stored order: instance culling with preserved instance order draws them in that order.
			for (int32 Run = 0; Run < Visible.NumRuns; ++Run)
			{
				Line += FString::Printf(TEXT(" [%u-%u]"), Visible.RunArray[Run * 2], Visible.RunArray[Run * 2 + 1]);
			}
			Lines.Add(MoveTemp(Line));
		}
		Lines.Sort([](const FString& A, const FString& B) { return IsLessCaseSensitive(A, B); });

		Out += FString::Printf(TEXT("[Shadow] %s Commands=%d\n"), *Key, Lines.Num());
		for (const FString& Line : Lines)
		{
			Out += Line;
			Out += TEXT('\n');
		}
	}

	static bool IsResourceMember(EUniformBufferBaseType BaseType)
	{
		return BaseType != UBMT_INT32 && BaseType != UBMT_UINT32 && BaseType != UBMT_FLOAT32
			&& BaseType != UBMT_NESTED_STRUCT && BaseType != UBMT_INCLUDED_STRUCT;
	}

	void AppendParameterFields(FString& Out, const FShaderParametersMetadata& Metadata, const uint8* Data, const FString& Prefix)
	{
		for (const FShaderParametersMetadata::FMember& Member : Metadata.GetMembers())
		{
			const FString Name = Prefix + Member.GetName();
			const EUniformBufferBaseType BaseType = Member.GetBaseType();
			const uint8* MemberData = Data + Member.GetOffset();

			if (BaseType == UBMT_NESTED_STRUCT || BaseType == UBMT_INCLUDED_STRUCT)
			{
				const FShaderParametersMetadata& Nested = *Member.GetStructMetadata();
				const uint32 NumElements = FMath::Max(Member.GetNumElements(), 1u);
				for (uint32 Element = 0; Element < NumElements; ++Element)
				{
					const FString ElementPrefix = Member.GetNumElements() > 0 ? FString::Printf(TEXT("%s[%u]."), *Name, Element) : Name + TEXT(".");
					AppendParameterFields(Out, Nested, MemberData + Element * Nested.GetSize(), ElementPrefix);
				}
				continue;
			}

			if (BaseType == UBMT_RDG_TEXTURE_ACCESS_ARRAY || BaseType == UBMT_RDG_BUFFER_ACCESS_ARRAY || BaseType == UBMT_RENDER_TARGET_BINDING_SLOTS
				|| BaseType == UBMT_RESOURCE_COLLECTION || BaseType == UBMT_DESCRIPTOR_RANGE)
			{
				// Containers with their own layout; uniform buffers (the dumped structs) cannot hold them.
				ensureMsgf(false, TEXT("%s: the parameter dump does not walk member type %d."), *Name, int32(BaseType));
				Out += FString::Printf(TEXT("%s = <unsupported>\n"), *Name);
				continue;
			}

			if (IsResourceMember(BaseType))
			{
				// Resource members (and resource array elements) are stored as pointers.
				Out += Name;
				Out += TEXT(" =");
				const uint32 NumResources = FMath::Max(Member.GetNumElements(), 1u);
				for (uint32 Element = 0; Element < NumResources; ++Element)
				{
					const void* Resource = reinterpret_cast<const void* const*>(MemberData)[Element];
					Out += Resource ? TEXT(" <set>") : TEXT(" <null>");
				}
				Out += TEXT('\n');
				continue;
			}

			const uint32 NumComponents = Member.GetNumRows() * Member.GetNumColumns();
			const uint32 NumElements = FMath::Max(Member.GetNumElements(), 1u);
			const uint32 ElementStride = Member.GetNumElements() > 0 ? Align(NumComponents * sizeof(uint32), SHADER_PARAMETER_ARRAY_ELEMENT_ALIGNMENT) : NumComponents * sizeof(uint32);
			Out += Name;
			Out += TEXT(" =");
			for (uint32 Element = 0; Element < NumElements; ++Element)
			{
				const uint8* ElementData = MemberData + Element * ElementStride;
				for (uint32 Component = 0; Component < NumComponents; ++Component)
				{
					const uint8* ComponentData = ElementData + Component * sizeof(uint32);
					switch (BaseType)
					{
					case UBMT_INT32: Out += FString::Printf(TEXT(" %d"), *reinterpret_cast<const int32*>(ComponentData)); break;
					case UBMT_UINT32: Out += FString::Printf(TEXT(" %u"), *reinterpret_cast<const uint32*>(ComponentData)); break;
					// Nine significant digits tell every pair of distinct floats apart, so a parity diff sees a change in the last bit.
					default: Out += FString::Printf(TEXT(" %.9g"), *reinterpret_cast<const float*>(ComponentData)); break;
					}
				}
			}
			Out += TEXT('\n');
		}
	}

	static void AppendViewUniformBuffer(FString& Out, const FString& Key, const FProjectedShadowInfo& Shadow)
	{
		// The key stays ShadowDepthView so dumps compare line by line with existing baselines.
		const FViewUniformShaderParameters* Parameters = Shadow.RasterView ? Shadow.RasterView->GetDebugUniformParameters() : nullptr;
		ensureMsgf(Parameters || !Shadow.RasterView, TEXT("The raster view was built without the dump pending, so its uniform buffer parameters were not kept"));
		Out += FString::Printf(TEXT("[Shadow] %s ShadowDepthView=%d\n"), *Key, Shadow.RasterView != nullptr);
		if (Parameters)
		{
			AppendParameterFields(Out, *FViewUniformShaderParameters::FTypeInfo::GetStructMetadata(), reinterpret_cast<const uint8*>(Parameters), TEXT("  "));
		}
	}

	/** Calls Function(const FPrimitiveSceneInfo&, const FString& Flags) for every light-primitive pair of the light. */
	template <typename FunctionType>
	static void ForEachLightPrimitivePair(const FScene& Scene, const FLightSceneInfo& Light, FunctionType&& Function)
	{
		const UE::Shadow::FLightPrimitivePairSceneExtension& LightPrimitivePairs = Scene.GetExtension<UE::Shadow::FLightPrimitivePairSceneExtension>();
		for (const UE::Shadow::FLightPrimitivePair& Pair : LightPrimitivePairs.GetPairs(Light.Id, UE::Shadow::EPairSet::All))
		{
			const UE::Shadow::FPairDecision& Decision = Pair.Decision;
			const FPrimitiveSceneInfo& Primitive = *Scene.GetPrimitiveSceneInfo(Pair.Primitive);
			const FPrimitiveSceneProxy& Proxy = *Primitive.Proxy;

			FString Flags;
			AppendFlag(Flags, Decision.CastsShadow(), TEXT("CastShadow"));
			AppendFlag(Flags, Decision.Casting == UE::Shadow::EPairCasting::DynamicWithPrecomputedShadow, TEXT("ShadowMapped"));
			AppendFlag(Flags, EnumHasAnyFlags(Decision.ObjectShadows, UE::Shadow::EPairObjectShadows::Translucent), TEXT("TranslucentObjectShadow"));
			AppendFlag(Flags, EnumHasAnyFlags(Decision.ObjectShadows, UE::Shadow::EPairObjectShadows::Inset), TEXT("InsetObjectShadow"));
			AppendFlag(Flags, EnumHasAnyFlags(Decision.Status, UE::Shadow::EPairStatus::UnbuiltShadow), TEXT("Unbuilt"));
			AppendFlag(Flags, Proxy.CastsSelfShadowOnly(), TEXT("SelfShadowOnly"));
			AppendFlag(Flags, Proxy.IsNaniteMesh(), TEXT("Nanite"));
			AppendFlag(Flags, Proxy.AllVertexFactoriesSupportGPUScene(), TEXT("SupportsGPUScene"));
			Function(Primitive, Flags);
		}
	}

	/**
	 * The scene's light-primitive pairs: every pair per light with its flags, the unbuilt counters and the
	 * mobile local light counts. Sorted by name, so two dumps compare line by line.
	 */
	static void AppendLightPrimitivePairs(FString& Out, const FScene& Scene)
	{
		TArray<FString> LightBlocks;
		TArray<FString> PairLines;
		for (const SceneData::FLightId LightId : Scene.LightSceneData.GetIdView())
		{
			const FLightSceneInfo& Light = *Scene.LightSceneData.LightSceneInfoCompact[LightId].LightSceneInfo;
			PairLines.Reset();
			ForEachLightPrimitivePair(Scene, Light, [&PairLines](const FPrimitiveSceneInfo& Primitive, const FString& Flags)
			{
				PairLines.Add(FString::Printf(TEXT("  %s Flags=%s\n"), *GetPrimitiveName(&Primitive), Flags.IsEmpty() ? TEXT("None") : *Flags));
			});
			PairLines.Sort(IsLessCaseSensitive);
			FString Block = FString::Printf(TEXT("Light %s|%s Pairs=%d Unbuilt=%d\n"), *Light.Proxy->GetOwnerNameOrLabel(), GetLightTypeName(Light.Proxy->GetLightType()),
				PairLines.Num(), Light.NumUnbuiltInteractions);
			for (const FString& Line : PairLines)
			{
				Block += Line;
			}

			LightBlocks.Add(MoveTemp(Block));
		}

		LightBlocks.Sort(IsLessCaseSensitive);

		TArray<FString> MobileLines;
		for (const SceneData::FPrimitiveId PrimitiveId : Scene.PrimitiveData.GetIdView())
		{
			const FPrimitiveSceneInfo* Primitive = Scene.GetPrimitiveSceneInfo(PrimitiveId);
			if (Primitive && Primitive->NumMobileDynamicLocalLights != 0)
			{
				MobileLines.Add(FString::Printf(TEXT("MobileDynamicLocalLights %s=%d\n"), *GetPrimitiveName(Primitive), Primitive->NumMobileDynamicLocalLights));
			}
		}

		MobileLines.Sort(IsLessCaseSensitive);

		Out += FString::Printf(TEXT("SceneUnbuilt=%d\n"), Scene.NumUncachedStaticLightingInteractions);
		for (const FString& Block : LightBlocks)
		{
			Out += Block;
		}

		for (const FString& Line : MobileLines)
		{
			Out += Line;
		}
	}

	static bool WriteFile(const FString& Directory, const FString& FileName, const FString& Text)
	{
		const FString Path = Directory / FileName;
		if (!FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOGF(LogShadowDebugDump, Error, "Cannot write %ls", *Path);
			return false;
		}
		return true;
	}

	bool IsDumpPending()
	{
		check(IsInRenderingThread());
		return !GDumpState.ArmedLabel.IsEmpty() || (!GDumpState.ActiveLabel.IsEmpty() && GDumpState.ActiveFrame == GFrameNumberRenderThread);
	}

	void DumpRendererShadows(FSceneRenderer& Renderer)
	{
		check(IsInRenderingThread());

		if (!GDumpState.ArmedLabel.IsEmpty() && GFrameNumberRenderThread != GDumpState.ArmedOnFrame)
		{
			GDumpState.ActiveLabel = MoveTemp(GDumpState.ArmedLabel);
			GDumpState.ArmedLabel.Reset();
			GDumpState.ActiveFrame = GFrameNumberRenderThread;
			GDumpState.NextRendererIndex = 0;
		}

		if (GDumpState.ActiveLabel.IsEmpty())
		{
			return;
		}

		if (GDumpState.ActiveFrame != GFrameNumberRenderThread)
		{
			GDumpState.ActiveLabel.Reset();
			return;
		}

		// Hit proxy renders (editor picking) set up no shadows.
		if (Renderer.ViewFamily.EngineShowFlags.As<FEditorShowFlags>().HitProxies)
		{
			return;
		}

		const int32 RendererIndex = GDumpState.NextRendererIndex++;

		struct FKeyedShadow
		{
			FString Key;
			FProjectedShadowInfo* Shadow;
		};
		// zach-lint: allow unreserved-fill one-shot debug dump of a few dozen shadows; counting first would be a second pass
		TArray<FKeyedShadow> Shadows;
		for (FVisibleLightInfo& VisibleLightInfo : Renderer.VisibleLightInfos)
		{
			for (FProjectedShadowInfo* Shadow : VisibleLightInfo.AllProjectedShadows)
			{
				Shadows.Add({ GetShadowKey(*Shadow), Shadow });
			}
		}
		Shadows.StableSort([](const FKeyedShadow& A, const FKeyedShadow& B) { return IsLessCaseSensitive(A.Key, B.Key); });

		// Colliding keys keep creation order and get an ordinal; the header counts them, so a parity diff that depends on that order shows.
		int32 NumDuplicateKeys = 0;
		FString PreviousKey;
		int32 Ordinal = 1;
		for (FKeyedShadow& Keyed : Shadows)
		{
			if (Keyed.Key.Equals(PreviousKey, ESearchCase::CaseSensitive))
			{
				Keyed.Key += FString::Printf(TEXT("#%d"), ++Ordinal);
				++NumDuplicateKeys;
			}
			else
			{
				PreviousKey = Keyed.Key;
				Ordinal = 1;
			}
		}

		FString Header;
		AppendRendererHeader(Header, Renderer, RendererIndex);
		Header += FString::Printf(TEXT("Shadows=%d DuplicateKeys=%d\n"), Shadows.Num(), NumDuplicateKeys);

		FString Requests = Header;
		FString MeshDrawCommands = Header;
		FString ViewUniformBuffer = Header;
		TArray<FString> CommandLines;
		for (const FKeyedShadow& Keyed : Shadows)
		{
			AppendShadowRequest(Requests, Keyed.Key, *Keyed.Shadow);
			AppendMeshDrawCommands(MeshDrawCommands, Keyed.Key, Renderer.Scene, *Keyed.Shadow, CommandLines);
			AppendViewUniformBuffer(ViewUniformBuffer, Keyed.Key, *Keyed.Shadow);
		}

		const FString Directory = FPaths::ProjectSavedDir() / TEXT("ShadowDumps") / GDumpState.ActiveLabel;
		if (RendererIndex == 0)
		{
			// A reused label replaces the earlier dump: stale files of renderers this frame does not have would show up in the comparison.
			const bool bRequireExists = false;
			const bool bTree = true;
			if (!IFileManager::Get().DeleteDirectory(*Directory, bRequireExists, bTree))
			{
				// No dump this frame at all: a partial one next to stale files would compare as a different frame.
				UE_LOGF(LogShadowDebugDump, Error, "Could not clear %ls; shadow dump skipped", *Directory);
				GDumpState.ActiveLabel.Reset();
				return;
			}
		}
		const FString Prefix = FString::Printf(TEXT("R%d"), RendererIndex);
		bool bWritten = WriteFile(Directory, Prefix + TEXT(".Requests.txt"), Requests);
		bWritten &= WriteFile(Directory, Prefix + TEXT(".MeshDrawCommands.txt"), MeshDrawCommands);
		bWritten &= WriteFile(Directory, Prefix + TEXT(".ViewUniformBuffer.txt"), ViewUniformBuffer);
		// Scene-level data only: the shadow counts of the renderer header must not mark the relation different.
		FString Relation = FString::Printf(TEXT("Relation of the scene of renderer %d\n"), RendererIndex);
		Renderer.Scene->WaitForLightPrimitivePairTask();
		AppendLightPrimitivePairs(Relation, *Renderer.Scene);
		bWritten &= WriteFile(Directory, Prefix + TEXT(".Relation.txt"), Relation);
		if (bWritten)
		{
			UE_LOGF(LogShadowDebugDump, Display, "Wrote shadow dump %ls/%ls (%d shadows)", *Directory, *Prefix, Shadows.Num());
		}
	}
}

#endif // UE_SHADOW_DEBUG_DUMP
