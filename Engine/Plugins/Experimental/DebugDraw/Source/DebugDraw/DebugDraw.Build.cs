// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class DebugDraw : ModuleRules
	{
		public DebugDraw(ReadOnlyTargetRules Target) : base(Target)
		{
			// Editor targets take the double-buffered pool handoff (no game-thread copy of the live set, ~2x pool residency).
			// Game targets keep the snapshot-copy path so memory-constrained platforms see no residency change.
			// A platform extension can override per platform if a devkit profiling workflow wants the fast path.
			bool bPoolDoubleBuffer = Target.Type == TargetType.Editor;
			PrivateDefinitions.Add("UE_DEBUG_DRAW_POOL_DOUBLE_BUFFER=" + (bPoolDoubleBuffer ? "1" : "0"));

			PublicDependencyModuleNames.AddRange(new string[]
			{
				"Core"
			});

			PrivateDependencyModuleNames.AddRange(new string[]
			{
				"AutoRTFM",
				"CoreUObject",
				"Engine",
				"Projects",
				"RenderCore",
				"RHI",
				// SlateCore + Slate are used only by the one-shot glyph table bake at module init
				// (BakeGlyphTable_GT, gated on UE_DEBUG_RENDERING_ENABLED).
				// The runtime Text() hot path never calls into Slate; pages are pinned via FTextureRHIRef so Slate eviction cannot reclaim them.
				"SlateCore",
				"Slate",
			});

			// Renderer is only used by the UE_DEBUG_RENDERING_ENABLED render path, which never compiles on servers.
			// Keep in lockstep with that macro: forcing it to 1 on a server target will fail to link without this dependency.
			if (Target.Type != TargetType.Server)
			{
				PrivateDependencyModuleNames.Add("Renderer");
			}
		}
	}
}
