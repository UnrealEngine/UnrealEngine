// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

[TestClass]
public class IWYUModeTests
{
	// Every spelling below is taken from a real include in Engine/Source.
	private static void AssertCandidates(string includeText, params string[] expected)
	{
		CollectionAssert.AreEqual(expected, IWYUMode.GetCompiledPlatformHeaderCandidates(includeText, "Windows"));
	}

	[TestMethod]
	public void TestEveryModuleIsUpdatedWithoutModuleToUpdate()
	{
		CollectionAssert.AreEqual(new[] { "ModuleA", "ModuleB" }, IWYUMode.GetModuleToUpdateNames(null, ["ModuleA", "ModuleB"]));
		CollectionAssert.AreEqual(new[] { "ModuleB" }, IWYUMode.GetModuleToUpdateNames("ModuleB", ["ModuleA", "ModuleB"]));
		CollectionAssert.AreEqual(Array.Empty<string>(), IWYUMode.GetModuleToUpdateNames("", []));
	}

	[TestMethod]
	public void TestPlainFormExpandsToDirectoryAndExtensionForms()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER(PlatformString.h)",
			"Windows/WindowsPlatformString.h", "WindowsPlatformString.h");
	}

	[TestMethod]
	public void TestPlainFormIgnoresTrailingPragmaComment()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER(PlatformFile.h) // IWYU pragma: export",
			"Windows/WindowsPlatformFile.h", "WindowsPlatformFile.h");
	}

	[TestMethod]
	public void TestPlainFormKeepsSuffixExtension()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER(StaticShaderPlatform.inl)",
			"Windows/WindowsStaticShaderPlatform.inl", "WindowsStaticShaderPlatform.inl");
	}

	[TestMethod]
	public void TestGeneratedFormIsNeverInADirectory()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER_GENERATED(RHIShaderPlatform.h)",
			"WindowsRHIShaderPlatform.h");
	}

	[TestMethod]
	public void TestPrefixedFormWithSpaceAfterComma()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER_WITH_PREFIX(Framework/Text, PlatformTextField.h)",
			"Framework/Text/Windows/WindowsPlatformTextField.h", "Framework/Text/WindowsPlatformTextField.h");
	}

	[TestMethod]
	public void TestPrefixedFormWithoutSpaceAfterComma()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER_WITH_PREFIX(Platform,TestRunner.h)",
			"Platform/Windows/WindowsTestRunner.h", "Platform/WindowsTestRunner.h");
	}

	[TestMethod]
	public void TestPrefixedFormWithNestedPrefix()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER_WITH_PREFIX(Apple/Platform, PlatformDynamicRHI.h)",
			"Apple/Platform/Windows/WindowsPlatformDynamicRHI.h", "Apple/Platform/WindowsPlatformDynamicRHI.h");
	}

	[TestMethod]
	public void TestUnrelatedMacroExpandsToNothing()
	{
		AssertCandidates("UE_INLINE_GENERATED_CPP_BY_NAME(JsonObject)");
		AssertCandidates("MY_SPECIAL_INCLUDE");
		AssertCandidates("\"HAL/PlatformString.h\"");
		AssertCandidates("<string.h>");
	}

	[TestMethod]
	public void TestMalformedMacroExpandsToNothing()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER");
		AssertCandidates("COMPILED_PLATFORM_HEADER(PlatformString.h");
		AssertCandidates("COMPILED_PLATFORM_HEADER_WITH_PREFIX(PlatformTextField.h)");
	}

	private static IWYUInfo Info(string file)
	{
		return new IWYUInfo { File = "d:/p/" + file };
	}

	private static IWYUIncludeEntry Sees(IWYUInfo includer, IWYUInfo? included, string printable)
	{
		IWYUIncludeEntry entry = new() { Full = included?.File ?? "d:/p/ThirdParty/" + printable, Printable = printable, Resolved = included };
		includer.IncludesSeenInFile.Add(entry);
		return entry;
	}

	private static (SortedSet<string> Includes, Dictionary<string, string> Paths, bool Kept) Carry(IWYUInfo info, string target, bool forwardDeclaration)
	{
		SortedSet<string> includes = [];
		Dictionary<string, string> paths = [];
		bool kept = IWYUMode.KeepSeenCarrier(info, target, forwardDeclaration, includes, paths);
		return (includes, paths, kept);
	}

	[TestMethod]
	public void TestUnspelledThirdPartyIncludeKeepsItsSeenCarrier()
	{
		IWYUInfo style = Info("Style.h");
		IWYUInfo kept = Info("Kept.h");
		IWYUInfo debugUtilities = Info("DebugUtilities.h");
		IWYUIncludeEntry keptEntry = Sees(style, kept, "Kept.h");
		Sees(style, debugUtilities, "DebugUtilities.h");
		string imgui = Sees(debugUtilities, null, "imgui.h").Full;
		style.Includes.Add(keptEntry);
		kept.SeenTransitiveIncludes.Add("d:/p/Other.h");

		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(style, imgui, false));
		(SortedSet<string> includes, Dictionary<string, string> paths, bool carried) = Carry(style, imgui, false);
		Assert.IsTrue(carried);
		CollectionAssert.AreEqual(new[] { "\"DebugUtilities.h\"" }, includes.ToArray());
		Assert.AreEqual(debugUtilities.File, paths["\"DebugUtilities.h\""]);

		kept.SeenTransitiveIncludes.Add(imgui);
		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(style, imgui, false));
	}

	[TestMethod]
	public void TestAddedNeedThatSuppliesAnEarlierNeedIsDecidedFirst()
	{
		// The record lists a need before the need whose closure supplies it; deciding it first kept both adds, and the next run dropped it
		IWYUInfo package = Info("UObject/Package.h");
		IWYUInfo tags = Info("NativeGameplayTags.h");
		tags.SeenTransitiveIncludes.Add(package.File);
		tags.SeenTransitiveIncludes.Add("d:/p/GameplayTagContainer.h");
		package.SeenTransitiveIncludes.Add("d:/p/ObjectMacros.h");
		IWYUIncludeEntry packageNeed = new() { Full = package.File, Printable = "UObject/Package.h", Resolved = package, RequiredBeforeLine = 202 };
		IWYUIncludeEntry tagsNeed = new() { Full = tags.File, Printable = "NativeGameplayTags.h", Resolved = tags, RequiredBeforeLine = 459 };
		IWYUIncludeEntry unresolved = new() { Full = "d:/p/Unresolved.h", Printable = "Unresolved.h" };
		CollectionAssert.AreEqual(new[] { tagsNeed, packageNeed, unresolved }, IWYUMode.ExcusersFirst([packageNeed, unresolved, tagsNeed]));
		CollectionAssert.AreEqual(new[] { tagsNeed, packageNeed, unresolved }, IWYUMode.ExcusersFirst([unresolved, tagsNeed, packageNeed]));
	}

	[TestMethod]
	public void TestGeneratedSourceNeedKeepsTheOwningFileSpelling()
	{
		// The file spells the header through its module's Public folder; its inlined .gen.cpp needs the module-relative spelling
		IWYUInfo cpp = Info("PhaseTransitionData.cpp");
		IWYUInfo phaseSelection = Info("Public/Transitions/PhaseSelection.h");
		Sees(cpp, phaseSelection, "ConditionalTransitionsRuntime/Public/Transitions/PhaseSelection.h").Line = 6;
		IWYUIncludeEntry need = new() { Full = phaseSelection.File, Printable = "Transitions/PhaseSelection.h", Resolved = phaseSelection, RequiredBeforeLine = 3 };

		IWYUIncludeEntry transferred = IWYUMode.WithSpellingSeenInFile(need, cpp);
		Assert.AreEqual("ConditionalTransitionsRuntime/Public/Transitions/PhaseSelection.h", transferred.Printable);
		Assert.AreEqual(need.Full, transferred.Full);
		Assert.AreEqual(3, transferred.RequiredBeforeLine);
		Assert.AreEqual("Transitions/PhaseSelection.h", need.Printable);

		// The first spelled line wins when the file spells the header twice
		Sees(cpp, phaseSelection, "Transitions/PhaseSelection.h").Line = 10;
		Assert.AreEqual("ConditionalTransitionsRuntime/Public/Transitions/PhaseSelection.h", IWYUMode.WithSpellingSeenInFile(need, cpp).Printable);

		IWYUInfo unspelled = Info("Other.cpp");
		Assert.AreSame(need, IWYUMode.WithSpellingSeenInFile(need, unspelled));
	}

	[TestMethod]
	public void TestUnspelledThirdPartyIncludeBehindAnotherThirdPartyHeaderIsAdded()
	{
		IWYUInfo metadata = Info("ReplayMetadata.h");
		IWYUInfo utils = Info("ReplayFlatbuffersUtils.h");
		Sees(metadata, utils, "ReplayFlatbuffersUtils.h");
		Sees(utils, null, "flatbuffers/flatbuffers.h");
		IWYUIncludeEntry builder = new() { Full = "d:/p/ThirdParty/flatbuffers/flatbuffer_builder.h", Printable = "flatbuffers/flatbuffer_builder.h" };

		SortedSet<string> includes = [];
		Dictionary<string, string> paths = [];
		IWYUMode.KeepUnspelledExternalInclude(metadata, builder, includes, paths);
		CollectionAssert.AreEqual(new[] { "\"flatbuffers/flatbuffer_builder.h\"" }, includes.ToArray());
		Assert.AreEqual(builder.Full, paths["\"flatbuffers/flatbuffer_builder.h\""]);

		includes.Clear();
		paths.Clear();
		IWYUInfo kept = Info("Kept.h");
		metadata.Includes.Add(Sees(metadata, kept, "Kept.h"));
		Sees(kept, null, "flatbuffers/flatbuffers.h");
		IWYUMode.KeepUnspelledExternalInclude(metadata, builder, includes, paths);
		Assert.AreEqual(0, includes.Count);

		Sees(utils, null, "flatbuffers/flatbuffer_builder.h");
		IWYUMode.KeepUnspelledExternalInclude(metadata, builder, includes, paths);
		CollectionAssert.AreEqual(new[] { "\"ReplayFlatbuffersUtils.h\"" }, includes.ToArray());
	}

	[TestMethod]
	public void TestCarrierIgnoresIncludesThisPassRemoves()
	{
		IWYUInfo style = Info("Style.h");
		IWYUInfo debugUtilities = Info("DebugUtilities.h");
		Sees(style, debugUtilities, "DebugUtilities.h");
		string imgui = Sees(debugUtilities, null, "imgui.h").Full;
		debugUtilities.RewrittenThisPass = true;

		Assert.IsFalse(Carry(style, imgui, false).Kept);
		debugUtilities.RecommendedIncludePaths.Add(imgui);
		Assert.IsTrue(Carry(style, imgui, false).Kept);
	}

	[TestMethod]
	public void TestSpelledIncludeThatStaysExcusesLikeAKeptOne()
	{
		IWYUInfo lint = Info("FogLint.cpp");
		IWYUInfo regionMap = Info("FogOfWarRegionMap.h");
		IWYUInfo platformMemory = Info("PlatformMemory.h");
		IWYUInfo removed = Info("Removed.h");
		IWYUIncludeEntry platformMemoryEntry = Sees(lint, platformMemory, "HAL/PlatformMemory.h");
		lint.Includes.Add(Sees(lint, regionMap, "FogOfWarRegionMap.h"));
		Sees(lint, removed, "Removed.h");
		lint.Includes.Add(new IWYUIncludeEntry { Full = "d:/p/ThirdParty/intrin.h", Printable = "intrin.h", System = true });
		lint.TransitiveIncludes.Add(regionMap.File);
		lint.TransitiveIncludes.Add(platformMemory.File);

		CollectionAssert.AreEqual(lint.Includes, IWYUMode.GetExcusingIncludes(lint, false));
		CollectionAssert.AreEqual(new[] { lint.Includes[0], lint.Includes[1], platformMemoryEntry }, IWYUMode.GetExcusingIncludes(lint, true));
	}

	[TestMethod]
	public void TestNeedIsDeliveredOnlyThroughAnotherNeed()
	{
		IWYUInfo registry = Info("QuestEditorViewRegistry.cpp");
		IWYUInfo objectH = Info("UObject/Object.h");
		IWYUInfo viewTypes = Info("QuestEditorViewTypes.h");
		IWYUInfo objectBase = Info("UObject/UObjectBase.h");
		registry.Includes.Add(new IWYUIncludeEntry { Full = objectH.File, Printable = "UObject/Object.h", Resolved = objectH });
		registry.Includes.Add(new IWYUIncludeEntry { Full = viewTypes.File, Printable = "QuestEditorViewTypes.h", Resolved = viewTypes });
		viewTypes.Includes.Add(new IWYUIncludeEntry { Full = objectBase.File, Printable = "UObject/UObjectBase.h", Resolved = objectBase });
		IWYUMode.CalculateTransitive(registry, registry, registry.TransitiveIncludes, null, false, false);

		Assert.IsTrue(registry.TransitiveIncludes.Contains(objectH.File));
		HashSet<string> delivered = IWYUMode.GetDeliveredByNeeds(registry);
		Assert.IsFalse(delivered.Contains(objectH.File));
		Assert.IsTrue(delivered.Contains(objectBase.File));

		viewTypes.Includes.Add(new IWYUIncludeEntry { Full = objectH.File, Printable = "UObject/Object.h", Resolved = objectH });
		Assert.IsTrue(IWYUMode.GetDeliveredByNeeds(registry).Contains(objectH.File));
	}

	[TestMethod]
	public void TestRewrittenHeaderSuppliesTheIncludesItAdds()
	{
		IWYUInfo component = Info("OfferInteractableComponent.h");
		IWYUInfo utils = Info("VerseInteropUtils.h");
		Sees(component, null, "Marketplace.offer_interactable_component.gen.h");
		IWYUIncludeEntry added = new() { Full = utils.File, Printable = "VerseInteropUtils.h", Resolved = utils };
		component.Includes.Add(added);
		component.RecommendedIncludePaths.Add(added.Full);
		component.RewrittenThisPass = true;

		HashSet<string> seen = [];
		IWYUMode.CalculateTransitive(component, component, seen, [], true, true);
		CollectionAssert.Contains(seen.ToArray(), utils.File);

		seen.Clear();
		component.RewrittenThisPass = false;
		IWYUMode.CalculateTransitive(component, component, seen, [], true, true);
		CollectionAssert.DoesNotContain(seen.ToArray(), utils.File);
	}

	[TestMethod]
	public void TestSeenWalkContinuesThroughFilesWithoutRecord()
	{
		IWYUInfo component = Info("Component.h");
		IWYUInfo utils = Info("VerseInteropUtils.h");
		IWYUInfo core = Info("CoreMinimal.h");
		Sees(utils, core, "CoreMinimal.h");
		IWYUIncludeEntry genH = Sees(component, null, "SceneGraph.tick_events.gen.h");
		string nestedGenH = "d:/p/VNI/SceneGraph.verse_types.gen.h";
		Dictionary<string, IWYUInfo> infos = new() { [component.File] = component, [utils.File] = utils, [core.File] = core };
		Dictionary<string, System.Collections.Concurrent.ConcurrentDictionary<string, byte>> graph = new()
		{
			[genH.Full] = new() { [nestedGenH] = 0 },
			[nestedGenH] = new() { [utils.File] = 0 },
			[utils.File] = new() { [core.File] = 0 },
		};
		genH.UnrecordedIncludes = IWYUMode.ResolveUnrecordedIncludes(graph, infos).GetValueOrDefault(genH.Full);

		HashSet<string> seen = [];
		IWYUMode.CalculateTransitive(component, component, seen, [], true, true);
		CollectionAssert.IsSubsetOf(new[] { genH.Full, nestedGenH, utils.File, core.File }, seen.ToArray());

		IWYUInfo cpp = Info("Component.cpp");
		Sees(cpp, component, "Component.h");
		(SortedSet<string> includes, _, bool kept) = Carry(cpp, utils.File, false);
		Assert.IsTrue(kept);
		CollectionAssert.AreEqual(new[] { "\"Component.h\"" }, includes.ToArray());
	}

	[TestMethod]
	public void TestSeenWalkFollowsIncludeNextOfATextParsedHeader()
	{
		IWYUInfo component = Info("OfferInteractableComponent.h");
		IWYUInfo typeHash = Info("TypeHash.h");
		IWYUInfo wrapper = Info("clang/include/stdint.h");
		IWYUInfo toolchain = Info("msvc/include/stdint.h");
		component.Includes.Add(Sees(component, typeHash, "Templates/TypeHash.h"));
		Sees(typeHash, wrapper, "stdint.h");
		Dictionary<string, IWYUInfo> infos = new() { [component.File] = component, [typeHash.File] = typeHash, [wrapper.File] = wrapper, [toolchain.File] = toolchain };
		Dictionary<string, System.Collections.Concurrent.ConcurrentDictionary<string, byte>> graph = new()
		{
			[typeHash.File] = new() { [wrapper.File] = 0 },
			[wrapper.File] = new() { [toolchain.File] = 0 },
		};
		typeHash.Source = new IWYUFile();
		IWYUMode.ResolveUnrecordedIncludes(graph, infos);
		Assert.AreEqual(1, typeHash.IncludesSeenInFile.Count);
		IWYUMode.CalculateTransitive(typeHash, typeHash, typeHash.SeenTransitiveIncludes, typeHash.SeenTransitiveForwardDeclarations, true, true);

		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(component, toolchain.File, false));
	}

	[TestMethod]
	public void TestKeptIncludeWithoutRecordSuppliesWhatTheGraphsShowItIncluding()
	{
		IWYUInfo header = Info("VerseUnlockChangedEvent.h");
		IWYUInfo utils = Info("VerseInteropUtils.h");
		IWYUIncludeEntry genH = Sees(header, null, "GameplayProgression.Unlocks.unlock_changed_event.gen.h");
		header.Includes.Add(genH);
		Dictionary<string, IWYUInfo> infos = new() { [header.File] = header, [utils.File] = utils };
		Dictionary<string, System.Collections.Concurrent.ConcurrentDictionary<string, byte>> graph = new()
		{
			[genH.Full] = new() { [utils.File] = 0 },
		};
		genH.UnrecordedIncludes = IWYUMode.ResolveUnrecordedIncludes(graph, infos).GetValueOrDefault(genH.Full);
		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(header, utils.File, false));

		IWYUMode.CalculateUnrecordedSeenClosures(header, false);
		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(header, utils.File, false));
	}

	[TestMethod]
	public void TestForwardDeclarationIsSuppliedByAKeptIncludeReachingItsProvider()
	{
		IWYUInfo module = Info("VestaModule.h");
		IWYUInfo kept = Info("Kept.h");
		string moduleInterface = "d:/p/Modules/ModuleInterface.h";
		module.Includes.Add(new IWYUIncludeEntry { Full = kept.File, Printable = "Kept.h", Resolved = kept });
		kept.SeenTransitiveIncludes.Add(moduleInterface);
		IWYUForwardEntry forward = new() { Printable = "class IModuleInterface;", Present = false, Providers = [moduleInterface] };

		Assert.IsTrue(IWYUMode.IsProvidedByKeptInclude(module, forward));
		Assert.IsFalse(IWYUMode.IsProvidedByKeptInclude(module, forward, new HashSet<string> { kept.File }));
		Assert.IsFalse(IWYUMode.IsProvidedByKeptInclude(module, forward with { Providers = [] }));
		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(module, forward.Printable, true));

		IWYUInfo cpp = Info("VestaModule.cpp");
		Sees(cpp, null, "Modules/ModuleInterface.h").Full = moduleInterface;
		SortedSet<string> includes = [];
		Dictionary<string, string> paths = [];
		Assert.IsTrue(IWYUMode.KeepSeenProvider(cpp, forward, includes, paths));
		CollectionAssert.AreEqual(new[] { "\"Modules/ModuleInterface.h\"" }, includes.ToArray());
		Assert.AreEqual(moduleInterface, paths["\"Modules/ModuleInterface.h\""]);
	}

	[TestMethod]
	public void TestCppForwardDeclarationKeepsTheSeenIncludeThatSuppliesIt()
	{
		const string Declaration = "extern bool bValidity;";
		IWYUInfo actor = Info("Actor.cpp");
		IWYUInfo unrelated = Info("Unrelated.h");
		IWYUInfo utility = Info("Utility.h");
		IWYUInfo prop = Info("Prop.h");
		Sees(actor, unrelated, "Unrelated.h");
		Sees(actor, utility, "Utility.h");
		Sees(utility, prop, "Prop.h");
		Sees(prop, actor, "Actor.cpp");
		prop.ForwardDeclarations.Add(new IWYUForwardEntry { Printable = Declaration, Present = true });

		(SortedSet<string> includes, _, bool carried) = Carry(actor, Declaration, true);
		Assert.IsTrue(carried);
		CollectionAssert.AreEqual(new[] { "\"Utility.h\"" }, includes.ToArray());
		Assert.IsFalse(Carry(actor, "class FMissing;", true).Kept);

		IWYUIncludeEntry keptEntry = new() { Full = unrelated.File, Printable = "Unrelated.h", Resolved = unrelated };
		actor.Includes.Add(keptEntry);
		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(actor, Declaration, true));
		unrelated.SeenTransitiveForwardDeclarations.Add(Declaration);
		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(actor, Declaration, true));
	}

	[TestMethod]
	public void TestForwardDeclarationIsNotExcusedByAnIncludeSpelledAfterCode()
	{
		const string Declaration = "class UObject;";
		IWYUInfo utils = Info("FortEngineUtils.h");
		IWYUInfo evo = Info("EvoEngineUtils.h");
		utils.Includes.Add(Sees(utils, evo, "EvoEngineUtils.h"));
		evo.SeenTransitiveForwardDeclarations.Add(Declaration);
		HashSet<string> unplaced = [evo.File];

		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(utils, Declaration, true));
		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(utils, Declaration, true, unplaced));
		Assert.IsFalse(IWYUMode.KeepSeenCarrier(utils, Declaration, true, [], [], unplaced));

		IWYUIncludeEntry anywhere = new() { Printable = "CoreTypes.h" };
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(anywhere, 10, anywhere, 13));
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(anywhere, 47, anywhere, 13));
	}

	[TestMethod]
	public void TestConditionalIncludeAboveCodeSuppliesAForwardDeclarationUsedUnderItsCondition()
	{
		string[] lines =
		[
			"#include \"PrefabManager.h\"",
			"",
			"#if !UE_BUILD_SHIPPING",
			"#include \"SpawnLocation.h\"",
			"#endif",
			"",
			"void Setup();",
			"",
			"#if !UE_BUILD_SHIPPING",
			"void Spawn(ISpawnLocation* Location);",
			"#endif",
			"#if WITH_EDITOR",
			"#include \"EditorOnly.h\"",
			"#endif",
		];
		const string Spawn = "d:/p/SpawnLocation.h";
		const string Editor = "d:/p/EditorOnly.h";
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		Dictionary<string, int> spelled = new() { [Spawn] = 4, [Editor] = 13 };
		HashSet<string> unplaced = [Spawn, Editor];
		int firstCodeLine = IWYUMode.GetFirstCodeLine(lines);
		IReadOnlySet<string> Unplaced(int[][]? useChains) => IWYUMode.GetUnplacedForForward(lines, blocks, parents, spelled, firstCodeLine, unplaced, useChains);

		CollectionAssert.AreEquivalent(new[] { Editor }, Unplaced([[9]]).ToArray());
		Assert.AreSame(unplaced, Unplaced(null));
		Assert.AreSame(unplaced, Unplaced([[9], []]));
		Assert.AreSame(unplaced, Unplaced([[12]]));
	}

	[TestMethod]
	public void TestConditionalBlocksSkipTheIncludeGuard()
	{
		string[] traces =
		[
			"#pragma once",
			"#include \"Athena/AI/FortPlayerBotUtils.h\"",
			"#if WITH_EDITOR",
			"#include \"AITraceManager.h\"",
			"#else",
			"#include \"Other.h\"",
			"#endif",
			"class UObject;",
		];
		CollectionAssert.AreEqual(new[] { 0, 0, 1, 1, 2, 2, 0, 0 }, IWYUMode.GetConditionalBlocks(traces));

		string[] guarded = ["// c", "#ifndef FOO_H", "#define FOO_H", "#include \"A.h\"", "#ifdef BAR", "#include \"B.h\"", "#endif", "#endif"];
		CollectionAssert.AreEqual(new[] { 0, 0, 0, 0, 1, 1, 0, 0 }, IWYUMode.GetConditionalBlocks(guarded));

		string[] notGuard = ["#ifndef UE_BUILD_SHIPPING", "#include \"A.h\"", "#endif", "#include \"B.h\""];
		CollectionAssert.AreEqual(new[] { 0, 1, 0, 0 }, IWYUMode.GetConditionalBlocks(notGuard));
	}

	private static string[] RemoveIncludeLines(string[] lines, params string[] removedLines)
	{
		bool[] removed = [.. lines.Select(line => removedLines.Contains(line))];
		bool[] emptied = IWYUMode.GetEmptiedConditionalLines(lines, IWYUMode.MaskBlockCommentLines(lines), removed, null);
		return [.. lines.Where((line, index) => !removed[index] && !emptied[index])];
	}

	[TestMethod]
	public void TestRewriteKeepsTheFilesByteOrderMark()
	{
		string path = Path.GetTempFileName();
		try
		{
			File.WriteAllText(path, "#include \"A.h\"\n", new UTF8Encoding(true));
			IWYUMode.WriteAllLinesRetrying(path, ["#include \"B.h\""], NullLogger.Instance);
			Assert.IsTrue(IWYUMode.HasUtf8ByteOrderMark(path));
			Assert.AreEqual("#include \"B.h\"", File.ReadAllLines(path).Single());

			File.WriteAllText(path, "#include \"A.h\"\n", new UTF8Encoding(false));
			IWYUMode.WriteAllLinesRetrying(path, ["#include \"B.h\""], NullLogger.Instance);
			Assert.IsFalse(IWYUMode.HasUtf8ByteOrderMark(path));
		}
		finally
		{
			File.Delete(path);
		}
	}

	[TestMethod]
	public void TestEmptiedConditionalBlockIsRemovedWhole()
	{
		string[] lines = ["#include \"A.h\"", "", "#if WITH_EDITOR", "#include \"Editor.h\"", "#endif", "", "#include \"B.h\""];
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "", "#include \"B.h\"" }, RemoveIncludeLines(lines, "#include \"Editor.h\""));

		string[] adjacent = ["#include \"A.h\"", "#if WITH_EDITOR", "#include \"Editor.h\"", "", "#endif", "#include \"B.h\""];
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "#include \"B.h\"" }, RemoveIncludeLines(adjacent, "#include \"Editor.h\""));
	}

	[TestMethod]
	public void TestConditionalBlockWithAKeptBranchStays()
	{
		string[] lines = ["#if WITH_EDITOR", "#include \"Editor.h\"", "#else", "#include \"Other.h\"", "#endif"];
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITOR", "#else", "#include \"Other.h\"", "#endif" }, RemoveIncludeLines(lines, "#include \"Editor.h\""));

		string[] bothRemoved = ["#include \"A.h\"", "#if WITH_EDITOR", "#include \"Editor.h\"", "#elif WITH_SERVER_CODE", "#include \"Server.h\"", "#else", "", "#endif"];
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"" }, RemoveIncludeLines(bothRemoved, "#include \"Editor.h\"", "#include \"Server.h\""));

		string[] withCode = ["#if WITH_EDITOR", "#include \"Editor.h\"", "#define FOO 1", "#endif"];
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITOR", "#define FOO 1", "#endif" }, RemoveIncludeLines(withCode, "#include \"Editor.h\""));
	}

	[TestMethod]
	public void TestEmptiedNestedConditionalBlockEmptiesItsParent()
	{
		string[] lines = ["#include \"A.h\"", "#if WITH_EDITOR", "#ifdef FOO", "#include \"Foo.h\"", "#endif", "#include \"Editor.h\"", "#endif", "#include \"B.h\""];
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "#include \"B.h\"" }, RemoveIncludeLines(lines, "#include \"Foo.h\"", "#include \"Editor.h\""));
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "#if WITH_EDITOR", "#include \"Editor.h\"", "#endif", "#include \"B.h\"" }, RemoveIncludeLines(lines, "#include \"Foo.h\""));

		string[] withEmptyInner = ["#if WITH_EDITOR", "#ifdef FOO", "#endif", "#include \"Editor.h\"", "#endif"];
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITOR", "#ifdef FOO", "#endif", "#endif" }, RemoveIncludeLines(withEmptyInner, "#include \"Editor.h\""));
	}

	[TestMethod]
	public void TestConditionalBlockEmptyInTheInputStays()
	{
		string[] lines = ["#include \"A.h\"", "#if WITH_EDITOR", "", "#endif", "#include \"B.h\""];
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "#if WITH_EDITOR", "", "#endif" }, RemoveIncludeLines(lines, "#include \"B.h\""));
	}

	[TestMethod]
	public void TestConditionalBlockKeepingACommentStays()
	{
		string[] lines = ["#if WITH_EDITOR", "// Editor only", "#include \"Editor.h\"", "#endif"];
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITOR", "// Editor only", "#endif" }, RemoveIncludeLines(lines, "#include \"Editor.h\""));

		string[] blockComment = ["#if WITH_EDITOR", "/*", "#include \"Old.h\"", "*/", "#include \"Editor.h\"", "#endif"];
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITOR", "/*", "#include \"Old.h\"", "*/", "#endif" }, RemoveIncludeLines(blockComment, "#include \"Editor.h\""));
	}

	[TestMethod]
	public void TestConditionalBlockHoldingAnAnchorOfAddedLinesStays()
	{
		string[] lines = ["#if WITH_EDITOR", "#include \"Editor.h\"", "#endif"];
		bool[] removed = [false, true, false];
		CollectionAssert.AreEqual(new[] { false, false, false }, IWYUMode.GetEmptiedConditionalLines(lines, lines, removed, [1]));
		CollectionAssert.AreEqual(new[] { true, true, true }, IWYUMode.GetEmptiedConditionalLines(lines, lines, removed, [2]));
	}

	[TestMethod]
	public void TestEmptiedConditionalBlockRemovalIsIdempotent()
	{
		string[] lines = ["#include \"A.h\"", "", "#if WITH_EDITOR", "#ifdef FOO", "#include \"Foo.h\"", "#endif", "#include \"Editor.h\"", "#endif", "", "#if WITH_SERVER_CODE", "#endif", "", "void Foo();"];
		string[] once = RemoveIncludeLines(lines, "#include \"Foo.h\"", "#include \"Editor.h\"");
		CollectionAssert.AreEqual(new[] { "#include \"A.h\"", "", "#if WITH_SERVER_CODE", "#endif", "", "void Foo();" }, once);
		Assert.IsFalse(IWYUMode.GetEmptiedConditionalLines(once, IWYUMode.MaskBlockCommentLines(once), new bool[once.Length], null).Any(emptied => emptied));
		CollectionAssert.AreEqual(once, RemoveIncludeLines(once));
	}

	[TestMethod]
	public void TestAddedIncludeSharesTheBlockOfTheFirstIncludeBlock()
	{
		string[] gated = ["#pragma once", "#if WITH_GAMEPLAY_DEBUGGER_CORE", "#include \"A.h\"", "#include \"B.h\"", "struct FFoo {};", "#endif"];
		Dictionary<string, int> spelled = new() { ["A.h"] = 3, ["B.h"] = 4 };
		Assert.AreEqual(1, IWYUMode.GetAddedIncludeBlock(spelled, IWYUMode.GetConditionalBlocks(gated), 5));

		string[] partly = ["#pragma once", "#include \"A.h\"", "#if WITH_EDITOR", "#include \"B.h\"", "#endif", "struct FFoo {};"];
		spelled = new() { ["A.h"] = 2, ["B.h"] = 4 };
		Assert.AreEqual(0, IWYUMode.GetAddedIncludeBlock(spelled, IWYUMode.GetConditionalBlocks(partly), 6));

		Assert.AreEqual(0, IWYUMode.GetAddedIncludeBlock(new Dictionary<string, int>(), IWYUMode.GetConditionalBlocks(gated), 5));
	}

	[TestMethod]
	public void TestIncludeBlockAfterLeadingForwardDeclarationsIsAboveCode()
	{
		string[] lines = ["#pragma once", "class AFoo;", "", "#include \"A.h\"", "#include \"B.h\"", "", "struct FFoo {};"];
		int firstCodeLine = IWYUMode.GetFirstCodeLine(lines);
		Assert.AreEqual(7, firstCodeLine);
		int includeBlockCodeLine = IWYUMode.GetIncludeBlockCodeLine(lines, lines, firstCodeLine);
		Assert.AreEqual(7, includeBlockCodeLine);

		IWYUIncludeEntry excuser = new() { Full = "B.h", Printable = "B.h" };
		IWYUIncludeEntry excused = new() { Full = "C.h", Printable = "C.h" };
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(excuser, 5, excused, includeBlockCodeLine));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(excuser, 0, excused, includeBlockCodeLine));

		string[] below = ["#pragma once", "#include \"A.h\"", .. Enumerable.Repeat("int X;", 11), "#include \"B.h\""];
		Assert.AreEqual(3, IWYUMode.GetIncludeBlockCodeLine(below, below, IWYUMode.GetFirstCodeLine(below)));
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(excuser, 14, excused, 3));
	}

	[TestMethod]
	public void TestIncludeBlockRunsOverAFewCodeLinesBetweenIncludes()
	{
		string[] lines = ["#include \"Module.h\"", "", "DEFINE_LOG_CATEGORY(LogFoo);", "", "#include \"A.h\"", "", "class FFoo;", "void Foo();"];
		int firstCodeLine = IWYUMode.GetFirstCodeLine(lines);
		Assert.AreEqual(3, firstCodeLine);
		int includeBlockCodeLine = IWYUMode.GetIncludeBlockCodeLine(lines, lines, firstCodeLine);
		Assert.AreEqual(8, includeBlockCodeLine);

		IWYUIncludeEntry excuser = new() { Full = "A.h", Printable = "A.h" };
		IWYUIncludeEntry excused = new() { Full = "C.h", Printable = "C.h" };
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(excuser, 5, excused, includeBlockCodeLine));

		string[] gated = ["#include \"Module.h\"", "", "#if WITH_FOO", "#include \"A.h\"", "#endif", "class FFoo;"];
		Assert.AreEqual(0, IWYUMode.GetFirstIncludeBlockLastInclude(gated));
	}

	[TestMethod]
	public void TestRequiredAddedIncludeTakesTheBlockOfItsAnchor()
	{
		string[] lines = ["#include \"Icon.h\"", "", "#if WITH_FOO", "#include \"A.h\"", "void F() {}", "#else", "#include \"B.h\"", "#endif"];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines);
		Assert.AreNotEqual(0, blocks[3]);
		Assert.AreEqual(blocks[3], IWYUMode.GetAddedIncludeBlock(lines, blocks, 5, 0));
		Assert.AreEqual(0, IWYUMode.GetAddedIncludeBlock(lines, blocks, 0, 0));
	}

	[TestMethod]
	public void TestForwardDeclarationsNeverSplitADeclarationHeadFromItsBrace()
	{
		List<string> lines = ["#pragma once", "#include \"Internationalization/Text.h\"", "namespace PreloadText", "{", "}"];
		IWYUMode.InsertForwardDeclarations(lines, 1, -1, ["class FError;"]);
		CollectionAssert.AreEqual(new[] { "#pragma once", "#include \"Internationalization/Text.h\"", "", "class FError;", "", "namespace PreloadText", "{", "}" }, lines);

		lines = ["#pragma once", "#include \"Internationalization/Text.h\"", "", "namespace PreloadText", "{", "}"];
		IWYUMode.InsertForwardDeclarations(lines, 1, -1, ["class FError;"]);
		CollectionAssert.AreEqual(new[] { "#pragma once", "#include \"Internationalization/Text.h\"", "", "class FError;", "", "namespace PreloadText", "{", "}" }, lines);
	}

	[TestMethod]
	public void TestRequiredIncludeTakesTheSlotOfTheIncludeAboveItsUse()
	{
		string[] lines =
		[
			"#pragma once",
			"#include \"CoreMinimal.h\"",
			"#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING",
			"#include \"HAL/IConsoleManager.h\"",
			"#endif",
		];
		Assert.AreEqual(1, IWYUMode.GetRequiredIncludeAnchor(lines, 3));
	}

	[TestMethod]
	public void TestRequiredIncludeSkipsIncludesInBlocksClosedBeforeItsUse()
	{
		string[] lines =
		[
			"#pragma once",
			"#include \"A.h\"",
			"#if WITH_EDITOR",
			"#include \"B.h\"",
			"#elif WITH_SERVER_CODE",
			"#include \"C.h\"",
			"#endif",
			"#if !UE_BUILD_SHIPPING",
			"#include \"D.h\"",
			"#endif",
		];
		Assert.AreEqual(1, IWYUMode.GetRequiredIncludeAnchor(lines, 8));
	}

	[TestMethod]
	public void TestRequiredIncludeStaysInTheBlockEnclosingItsUse()
	{
		string[] lines =
		[
			"#pragma once",
			"#if WITH_EDITOR",
			"#include \"A.h\"",
			"#  if !UE_BUILD_SHIPPING",
			"#include \"B.h\"",
			"#  endif",
			"#endif",
		];
		Assert.AreEqual(2, IWYUMode.GetRequiredIncludeAnchor(lines, 4));
	}

	[TestMethod]
	public void TestRequiredIncludeWithNoIncludeAboveItsUseFallsBackToPragmaOnceThenTheLineAbove()
	{
		string[] header =
		[
			"// Copyright",
			"#pragma once",
			"",
			"#if !UE_BUILD_SHIPPING",
			"#include \"A.h\"",
			"#endif",
		];
		Assert.AreEqual(1, IWYUMode.GetRequiredIncludeAnchor(header, 4));

		string[] cpp =
		[
			"// Copyright",
			"",
			"#if !UE_BUILD_SHIPPING",
			"#include \"A.h\"",
			"#endif",
		];
		Assert.AreEqual(1, IWYUMode.GetRequiredIncludeAnchor(cpp, 3));
		Assert.AreEqual(-1, IWYUMode.GetRequiredIncludeAnchor(cpp, 1));
	}

	[TestMethod]
	public void TestRequiredIncludeUsedBelowTheGeneratedHeaderGoesAboveIt()
	{
		string[] header =
		[
			"#pragma once",
			"#include \"A.h\"",
			"#include <type_traits>",
			"",
			"#include \"Foo.generated.h\"",
			"",
			"UCLASS()",
		];
		Assert.AreEqual(2, IWYUMode.GetRequiredIncludeAnchor(header, 7));

		string[] onlyGenerated =
		[
			"#pragma once",
			"",
			"#include \"Foo.generated.h\"",
			"",
			"UCLASS()",
		];
		Assert.AreEqual(0, IWYUMode.GetRequiredIncludeAnchor(onlyGenerated, 5));
	}

	[TestMethod]
	public void TestIncludeInsideBracesIsNeverAnAnchor()
	{
		string[] cpp =
		[
			"#include \"EvoMockData.h\"",
			"#include \"A.h\"",
			"const TArray<FData>& GetData()",
			"{",
			"	static const TArray<FData> Data = { // '{' \"}\"",
			"#include \"Data.generated.inl\"",
			"	};",
			"	return Data;",
			"}",
			"int32 Mask = 0x00'FF;",
		];
		CollectionAssert.AreEqual(new[] { 0, 0, 0, 0, 1, 2, 2, 1, 1, 0 }, IWYUMode.GetBraceDepths(cpp));
		Assert.AreEqual(1, IWYUMode.GetRequiredIncludeAnchor(cpp, 9));
	}

	[TestMethod]
	public void TestIncludeRequiredAboveALineIsExcusedOnlyByOnePlacedAboveIt()
	{
		IWYUIncludeEntry anywhere = new() { Printable = "HAL/IConsoleManager.h" };
		IWYUIncludeEntry requiredAt3 = new() { Printable = "Misc/AssertionMacros.h", RequiredBeforeLine = 3 };
		IWYUIncludeEntry requiredAt2 = new() { Printable = "CoreTypes.h", RequiredBeforeLine = 2 };
		IWYUIncludeEntry requiredAt5 = new() { Printable = "Misc/Build.h", RequiredBeforeLine = 5 };

		const int NoCode = int.MaxValue;
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(anywhere, 0, requiredAt3, NoCode));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(anywhere, 2, requiredAt3, NoCode));
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(anywhere, 4, requiredAt3, NoCode));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(requiredAt2, 0, requiredAt3, NoCode));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(requiredAt3, 0, requiredAt3, NoCode));
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(requiredAt5, 0, requiredAt3, NoCode));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(requiredAt5, 1, requiredAt3, NoCode));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(requiredAt3, 0, anywhere, NoCode));
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(requiredAt2, 6, requiredAt3, NoCode));
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(requiredAt2, 6, requiredAt3, 4));
	}

	[TestMethod]
	public void TestExcuserKeepsTheRequiredLineOfTheIncludeItExcused()
	{
		// World.h (spelled 4, needed by 76) excuses IConsoleManager.h (needed by 10), so BuildingActor.h spelled at 27 can no longer excuse World.h
		const int FirstCodeLine = 9;
		int worldLine = IWYUMode.GetExcuserRequiredBeforeLine(76, 10);
		Assert.AreEqual(10, worldLine);
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(0, 27, 76, FirstCodeLine));
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(0, 27, worldLine, FirstCodeLine));

		Assert.AreEqual(10, IWYUMode.GetExcuserRequiredBeforeLine(0, 10));
		Assert.AreEqual(10, IWYUMode.GetExcuserRequiredBeforeLine(10, 76));
		Assert.AreEqual(10, IWYUMode.GetExcuserRequiredBeforeLine(10, 0));
		Assert.AreEqual(0, IWYUMode.GetExcuserRequiredBeforeLine(0, 0));
	}

	[TestMethod]
	public void TestAddedExcuserNeededFurtherDownIsWrittenAboveTheIncludeItExcuses()
	{
		// The add needed by 77 excuses the add needed by 8 by taking line 8, so it goes after Text.h and a second run removes nothing
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"FortCompeteTournamentsFilter.h\"",
			"",
			"#include \"Containers/List.h\"",
			"#include \"Internationalization/Text.h\"",
			"",
			"static TAutoConsoleVariable<bool> CVarFilter(TEXT(\"Compete.Filter\"), true, TEXT(\"\"));",
		];
		const int FirstCodeLine = 8;
		int matchingHeaderLine = IWYUMode.GetMatchingHeaderLine(new Dictionary<string, int> { ["D:/Compete/Public/FortCompeteTournamentsFilter.h"] = 3, ["D:/Core/Public/Containers/List.h"] = 5 }, "FortCompeteTournamentsFilter.h");
		Assert.AreEqual(3, matchingHeaderLine);
		Assert.IsFalse(IWYUMode.IsPlacedAboveRequiredLine(77, 0, 8, FirstCodeLine));
		Assert.IsTrue(IWYUMode.IsAddWrittenAboveRequiredLine(0, false, 8, matchingHeaderLine));
		int excuserLine = IWYUMode.GetExcuserRequiredBeforeLine(77, 8);
		Assert.AreEqual(5, IWYUMode.GetRequiredIncludeAnchor(lines, excuserLine));

		Assert.IsFalse(IWYUMode.IsAddWrittenAboveRequiredLine(5, false, 8, matchingHeaderLine));
		Assert.IsFalse(IWYUMode.IsAddWrittenAboveRequiredLine(0, true, 8, matchingHeaderLine));
		Assert.IsFalse(IWYUMode.IsAddWrittenAboveRequiredLine(0, false, 0, matchingHeaderLine));
		Assert.IsFalse(IWYUMode.IsAddWrittenAboveRequiredLine(0, false, 3, matchingHeaderLine));
		// An add kept for its own need excuses the spelled Engine/World.h, which the next run would otherwise drop as transitively included
		Assert.IsTrue(IWYUMode.IsAddWrittenAboveRequiredLine(0, false, 8, matchingHeaderLine));
	}

	[TestMethod]
	public void TestConditionalAddExcusesFromItsAnchor()
	{
		// Both adds go to a new #if !UE_BUILD_SHIPPING group after the first include block, so the first excuses the second as once spelled
		Assert.IsTrue(IWYUMode.IsConditionalAddWrittenAboveRequiredLine(IWYUMode.AfterIncludeBlockAnchor, 20, 72, 4));
		// The add goes into the #if !UE_BUILD_SHIPPING branch after its last include at line 14, above the spelled IConsoleManager.h at 16
		Assert.IsTrue(IWYUMode.IsConditionalAddWrittenAboveRequiredLine(13, 20, 16, 3));
		Assert.IsTrue(IWYUMode.IsConditionalAddWrittenAboveRequiredLine(13, 20, 15, 3));
		Assert.IsFalse(IWYUMode.IsConditionalAddWrittenAboveRequiredLine(13, 20, 14, 3));
		Assert.IsFalse(IWYUMode.IsConditionalAddWrittenAboveRequiredLine(13, 20, 0, 3));
		Assert.IsFalse(IWYUMode.IsConditionalAddWrittenAboveRequiredLine(IWYUMode.AfterIncludeBlockAnchor, 20, 20, 4));
		// One anchored above the matching header is written after it
		Assert.IsFalse(IWYUMode.IsConditionalAddWrittenAboveRequiredLine(1, 20, 4, 4));
	}

	[TestMethod]
	public void TestFirstCodeLineSkipsCommentsAndDirectives()
	{
		string[] header =
		[
			"// Copyright",
			"#pragma once",
			"",
			"#include \"Base.h\"",
			"/* a block",
			"   class NotCode; */ /* more */",
			"#if WITH_TEST",
			"template<typename T> class TFoo",
			"{",
			"};",
			"#include \"Foo.inl\"",
			"#endif",
		];
		Assert.AreEqual(8, IWYUMode.GetFirstCodeLine(header));
		Assert.AreEqual(int.MaxValue, IWYUMode.GetFirstCodeLine(header[..7]));
		Assert.AreEqual(2, IWYUMode.GetFirstCodeLine(["/* x */", "/* y */ int32 Bar;"]));
		Assert.AreEqual(3, IWYUMode.GetFirstCodeLine(["#include \"A.h\"", "class FBar;", "int32 Bar;"]));
	}

	[TestMethod]
	public void TestLoneForwardDeclarations()
	{
		Assert.IsTrue(IWYUMode.IsLoneForwardDeclaration("class FBar;"));
		Assert.IsTrue(IWYUMode.IsLoneForwardDeclaration("struct F;"));
		Assert.IsTrue(IWYUMode.IsLoneForwardDeclaration("namespace A { class B; }"));
		Assert.IsTrue(IWYUMode.IsLoneForwardDeclaration("class FBar; // c"));
		Assert.IsFalse(IWYUMode.IsLoneForwardDeclaration("enum class E : uint8;"));
		Assert.IsFalse(IWYUMode.IsLoneForwardDeclaration("class FBar {"));
		Assert.IsFalse(IWYUMode.IsLoneForwardDeclaration("friend class X;"));
		Assert.IsFalse(IWYUMode.IsLoneForwardDeclaration("class ENGINE_API FBar;"));
	}

	[TestMethod]
	public void TestNeedStaysAboveTheSpelledNeedsItPrecedes()
	{
		Dictionary<string, int> spelled = new() { ["/B.h"] = 5, ["/C.h"] = 3, ["/X.h"] = 7 };
		IWYUIncludeEntry need = new() { Full = "/X.h", Before = ["/B.h", "/D.h"] };
		Assert.AreEqual(5, IWYUMode.GetRequiredBeforeLine(need, null, spelled));
		need.Before = ["/B.h", "/C.h"];
		Assert.AreEqual(3, IWYUMode.GetRequiredBeforeLine(need, null, spelled));
		need.RequiredBeforeLine = 2;
		Assert.AreEqual(2, IWYUMode.GetRequiredBeforeLine(need, null, spelled));
		need.RequiredBeforeLine = 0;
		need.Before = ["/D.h", "/X.h"];
		Assert.AreEqual(0, IWYUMode.GetRequiredBeforeLine(need, null, spelled));
		Assert.AreEqual(4, IWYUMode.GetRequiredBeforeLine(need, new Dictionary<string, int> { ["/X.h"] = 4 }, spelled));
		Assert.AreEqual(0, IWYUMode.GetRequiredBeforeLine(new IWYUIncludeEntry { Full = "/Y.h" }, null, spelled));
	}

	[TestMethod]
	public void TestCommonConditionPrefix()
	{
		CollectionAssert.AreEqual(Array.Empty<int>(),WhyIncludeLibrary.GetCommonConditionPrefix(null));
		CollectionAssert.AreEqual(Array.Empty<int>(),WhyIncludeLibrary.GetCommonConditionPrefix([]));
		CollectionAssert.AreEqual(new[] { 3, 9 }, WhyIncludeLibrary.GetCommonConditionPrefix([[3, 9]]));
		CollectionAssert.AreEqual(new[] { 3 }, WhyIncludeLibrary.GetCommonConditionPrefix([[3, 9], [3, 20]]));
		CollectionAssert.AreEqual(new[] { 3 }, WhyIncludeLibrary.GetCommonConditionPrefix([[3, 9], [3]]));
		CollectionAssert.AreEqual(Array.Empty<int>(),WhyIncludeLibrary.GetCommonConditionPrefix([[3, 9], [12]]));
		CollectionAssert.AreEqual(Array.Empty<int>(),WhyIncludeLibrary.GetCommonConditionPrefix([[3, 9], []]));
	}

	// Round 1 writes a forward declaration above the #if WITH_EDITOR includes; round 2 must keep them above the code
	private static readonly string[] s_junoGenerateTile =
	[
		"#include \"JunoGenerateTileCommandlet.h\"",
		"#include \"Engine/Engine.h\"",
		"",
		"#include UE_INLINE_GENERATED_CPP_BY_NAME(JunoGenerateTileCommandlet)",
		"",
		"#if WITH_EDITOR",
		"",
		"#include \"Editor.h\"",
		"#include \"Selection.h\"",
		"",
		"DEFINE_LOG_CATEGORY_STATIC(LogJuno, Log, All);",
		"void Run() {}",
		"#endif",
		"",
		"UJunoGenerateTileCommandlet::UJunoGenerateTileCommandlet() {}",
	];

	[TestMethod]
	public void TestForwardDeclarationsAboveNestedIncludesKeepThemExcusing()
	{
		const string Carrier = "#include \"Selection.h\"";
		int anchor = ForwardDeclarationAnchor(s_junoGenerateTile);
		Assert.AreEqual(3, anchor);
		List<string> rewritten = [.. s_junoGenerateTile];
		IWYUMode.InsertForwardDeclarations(rewritten, System.Math.Max(2, anchor), -1, ["class FSlateRenderer;"]);
		string[] secondPass = [.. rewritten];
		Assert.AreEqual(IWYUMode.GetFirstCodeLine(s_junoGenerateTile) + rewritten.Count - s_junoGenerateTile.Length, IWYUMode.GetFirstCodeLine(secondPass));
		Assert.AreEqual(IWYUMode.GetCodeEnclosingBlock(s_junoGenerateTile, IWYUMode.GetConditionalBlocks(s_junoGenerateTile, out List<int> firstParents), firstParents), IWYUMode.GetCodeEnclosingBlock(secondPass, IWYUMode.GetConditionalBlocks(secondPass, out List<int> parents), parents));
		int carrierLine = rewritten.IndexOf(Carrier) + 1;
		Assert.IsTrue(IWYUMode.IsPlacedAboveRequiredLine(0, carrierLine, 0, IWYUMode.GetIncludeBlockCodeLine(secondPass, secondPass, IWYUMode.GetFirstCodeLine(secondPass))));
	}

	[TestMethod]
	public void TestBlockCommentLinesAreNoDirectives()
	{
		string[] header =
		[
			"#include \"Base.h\"",
			"/**",
			"#include \"Example.h\"",
			"",
			"#if WITH_TEST",
			" */",
			"#include \"Real.h\" /* trailing",
			"   still comment */ #define NOT_SEEN",
			"const char* Text = \"/*\";",
			"#include \"AfterString.h\" // /*",
			"#include \"Last.h\"",
		];
		string[] masked = IWYUMode.MaskBlockCommentLines(header);
		CollectionAssert.AreEqual(new[]
		{
			"#include \"Base.h\"",
			"/**",
			"//#include \"Example.h\"",
			"",
			"//#if WITH_TEST",
			"// */",
			"#include \"Real.h\" /* trailing",
			"//   still comment */ #define NOT_SEEN",
			"const char* Text = \"/*\";",
			"#include \"AfterString.h\" // /*",
			"#include \"Last.h\"",
		}, masked);
		Assert.AreEqual(0, IWYUMode.GetRequiredIncludeAnchor(masked, 7));
	}

	[TestMethod]
	public void TestMatchingHeaderIgnoresPathAndCase()
	{
		Assert.IsTrue(IWYUMode.IsMatchingHeader("\"Core/ActorComponents/BabyCorgiStowComponent.h\"", "BabyCorgiStowComponent.h"));
		Assert.IsTrue(IWYUMode.IsMatchingHeader("\"foomodule.h\"", "FooModule.h"));
		Assert.IsFalse(IWYUMode.IsMatchingHeader("\"Templates/Function.h\"", "BabyCorgiStowComponent.h"));
		Assert.IsFalse(IWYUMode.IsMatchingHeader("\"Other/XFooModule.h\"", "FooModule.h"));
		Assert.IsFalse(IWYUMode.IsMatchingHeader("\"FooModule.h\"", ""));
	}

	[TestMethod]
	public void TestSpelledIncludeLinesKeyByFullPath()
	{
		string[] cpp =
		[
			"#include \"Foo.h\"",
			"#if WITH_EDITOR",
			"  #  include <Bar.h>",
			"#endif",
			"#include UE_INLINE_GENERATED_CPP_BY_NAME(Foo)",
			"#include \"Foo.h\"",
			"#include \"Unseen.h\"",
		];
		IWYUIncludeEntry[] seen =
		[
			new() { Printable = "Foo.h", Full = "D:/Mod/Public/Foo.h" },
			new() { Printable = "Bar.h", Full = "D:/Sys/Bar.h", System = true },
		];
		Dictionary<string, int> lines = IWYUMode.GetSpelledIncludeLines(cpp, seen);
		Assert.AreEqual(2, lines.Count);
		Assert.AreEqual(1, lines["D:/Mod/Public/Foo.h"]);
		Assert.AreEqual(3, lines["D:/Sys/Bar.h"]);
	}

	[TestMethod]
	public void TestSeenIncludeWithAStatedLineIsNeverTheUnseenSpellingAboveIt()
	{
		string[] cpp =
		[
			"#if !WITH_EDITOR",
			"#include \"Foo.h\"",
			"#else",
			"#include \"Foo.h\"",
			"#endif",
		];
		IWYUIncludeEntry[] seen = [new() { Printable = "Foo.h", Full = "D:/Mod/Public/Foo.h", Line = 4 }];
		Dictionary<string, int> lines = IWYUMode.GetSpelledIncludeLines(cpp, seen);
		Assert.AreEqual(4, lines["D:/Mod/Public/Foo.h"]);
	}

	[TestMethod]
	public void TestNeedsReplaceTheKeptIncludes()
	{
		IWYUInfo info = Info("D:/Mod/Public/A.h");
		info.Includes.Add(new() { Printable = "Carrier.h", Full = "D:/Mod/Public/Carrier.h", Reasons = ["carrier"] });
		info.Includes.Add(new() { Printable = "P.h", Full = "D:/Mod/Public/P.h", Reasons = ["use P"] });
		info.Includes.Add(new() { Printable = "Body.inl", Full = "D:/Mod/Public/Body.inl", InsideDecl = true });
		IWYUFile.UseNeeds(info, [new() { Printable = "P.h", Full = "D:/Mod/Public/P.h" }, new() { Printable = "Q.h", Full = "D:/Mod/Public/Q.h", Facades = ["D:/Mod/Public/P.h"] }]);
		Assert.IsTrue(info.HasNeeds);
		CollectionAssert.AreEqual(new[] { "D:/Mod/Public/P.h", "D:/Mod/Public/Q.h", "D:/Mod/Public/Body.inl" }, info.Includes.Select(include => include.Full).ToArray());
		CollectionAssert.AreEqual(new[] { "use P" }, info.Includes[0].Reasons.ToArray());
		CollectionAssert.AreEqual(new[] { "D:/Mod/Public/P.h" }, info.Includes[1].Facades);
	}

	[TestMethod]
	public void TestNeedTakesTheKeptIncludesSpelling()
	{
		IWYUInfo info = Info("D:/Mod/Private/A.cpp");
		info.Includes.Add(new() { Printable = "Sub/A.h", Full = "D:/Mod/Public/Sub/A.h", System = true });
		IWYUFile.UseNeeds(info, [new() { Printable = "Sub/A.h", Full = "D:/Mod/Public/Sub/A.h" }, new() { Printable = "B.h", Full = "D:/Mod/Public/B.h" }]);
		Assert.IsTrue(info.Includes[0].System);
		Assert.IsFalse(info.Includes[1].System);
	}

	[TestMethod]
	public void TestRewrittenHeaderNoLongerSuppliesTheIncludesItRemoves()
	{
		IWYUInfo layer = Info("CustomizableUIPreviewLayer.h");
		IWYUInfo types = Info("CustomizablePropertyTypes.h");
		IWYUInfo variant = Info("TVariant.h");
		Sees(layer, types, "CustomizablePropertyTypes.h");
		layer.Includes.Add(new() { Full = types.File, Printable = "CustomizablePropertyTypes.h", Resolved = types });
		Sees(types, variant, "Misc/TVariant.h");
		types.RewrittenThisPass = true;

		HashSet<string> seen = [];
		IWYUMode.CalculateTransitive(layer, layer, seen, [], true, true);
		CollectionAssert.Contains(seen.ToArray(), types.File);
		CollectionAssert.DoesNotContain(seen.ToArray(), variant.File);
		IWYUMode.CalculateTransitive(types, types, types.SeenTransitiveIncludes, types.SeenTransitiveForwardDeclarations, true, true);
		Assert.IsFalse(IWYUMode.IsSuppliedByKeptInclude(layer, variant.File, false));
		Assert.IsFalse(Carry(layer, variant.File, false).Kept);

		types.RecommendedIncludePaths.Add(variant.File);
		seen.Clear();
		IWYUMode.CalculateTransitive(layer, layer, seen, [], true, true);
		CollectionAssert.Contains(seen.ToArray(), variant.File);
		types.SeenTransitiveIncludes.Clear();
		IWYUMode.CalculateTransitive(types, types, types.SeenTransitiveIncludes, types.SeenTransitiveForwardDeclarations, true, true);
		Assert.IsTrue(IWYUMode.IsSuppliedByKeptInclude(layer, variant.File, false));
		Assert.IsTrue(Carry(layer, variant.File, false).Kept);
	}

	[TestMethod]
	public void TestSeenCarrierSuppliesWhatItsRewriteAdds()
	{
		IWYUInfo consumer = Info("Consumer.h");
		IWYUInfo carrier = Info("Carrier.h");
		IWYUInfo utils = Info("VerseInteropUtils.h");
		Sees(consumer, carrier, "Carrier.h");
		IWYUIncludeEntry added = new() { Full = utils.File, Printable = "VerseInteropUtils.h", Resolved = utils };
		carrier.Includes.Add(added);
		carrier.RecommendedIncludePaths.Add(added.Full);

		Assert.IsFalse(Carry(consumer, utils.File, false).Kept);
		carrier.RewrittenThisPass = true;
		(SortedSet<string> includes, _, bool kept) = Carry(consumer, utils.File, false);
		Assert.IsTrue(kept);
		CollectionAssert.AreEqual(new[] { "\"Carrier.h\"" }, includes.ToArray());
	}

	[TestMethod]
	public void TestRewrittenHeaderSuppliesTheForwardDeclarationsItAdds()
	{
		IWYUInfo consumer = Info("Consumer.h");
		IWYUInfo carrier = Info("Carrier.h");
		Sees(consumer, carrier, "Carrier.h");
		carrier.ForwardDeclarations.Add(new() { Printable = "class UWidget;", Present = false, Providers = [] });

		HashSet<string> forwards = [];
		IWYUMode.CalculateTransitive(carrier, carrier, [], forwards, true, true);
		Assert.AreEqual(0, forwards.Count);
		Assert.IsFalse(Carry(consumer, "class UWidget;", true).Kept);

		carrier.RewrittenThisPass = true;
		IWYUMode.CalculateTransitive(carrier, carrier, [], forwards, true, true);
		CollectionAssert.Contains(forwards.ToArray(), "class UWidget;");
		Assert.IsTrue(Carry(consumer, "class UWidget;", true).Kept);
	}

	private static readonly string[] s_hiredGuardModule =
	[
		"// Copyright Epic Games, Inc. All Rights Reserved.",
		"",
		"#include \"HiredGuardCommandsModule.h\"",
		"#include \"Modules/ModuleManager.h\"",
		"#include \"Characters.fort_character.gen.h\"",
		"#include \"HiredGuardCommands.HiredGuardCommands.gen.ipp\"",
		"",
		"#define LOCTEXT_NAMESPACE \"FCompanionAIModule\"",
	];

	[TestMethod]
	public void TestGeneratedSourceIncludeLine()
	{
		Dictionary<string, int> spelled = new() { ["d:/p/HiredGuardCommands.HiredGuardCommands.gen.ipp"] = 6 };
		Assert.AreEqual(6, IWYUMode.GetGeneratedSourceIncludeLine(s_hiredGuardModule, spelled, "d:/p/HiredGuardCommands.HiredGuardCommands.gen.ipp"));
		Assert.AreEqual(0, IWYUMode.GetGeneratedSourceIncludeLine(s_hiredGuardModule, spelled, "d:/p/Other.gen.ipp"));

		string[] cpp =
		[
			"#include \"Foo.h\"",
			"#include \"Bar.h\"",
			"  #  include UE_INLINE_GENERATED_CPP_BY_NAME( Foo )",
		];
		Assert.AreEqual(3, IWYUMode.GetGeneratedSourceIncludeLine(cpp, new Dictionary<string, int>(), "d:/p/Foo.gen.cpp"));
		Assert.AreEqual(0, IWYUMode.GetGeneratedSourceIncludeLine(cpp, new Dictionary<string, int>(), "d:/p/FooBar.gen.cpp"));
	}

	[TestMethod]
	public void TestIncludeTheGeneratedSourceNeedsGoesAboveIt()
	{
		IWYUInfo cpp = Info("HiredGuardCommandsModule.cpp");
		IWYUInfo header = Info("HiredGuardCommandsModule.h");
		IWYUInfo moduleManager = Info("ModuleManager.h");
		IWYUInfo statics = Info("VerseInteropStatics.h");
		string ipp = "d:/p/HiredGuardCommands.HiredGuardCommands.gen.ipp";
		cpp.Includes.Add(new() { Full = header.File, Printable = "HiredGuardCommandsModule.h", Resolved = header });
		cpp.Includes.Add(new() { Full = statics.File, Printable = "VerseInteropStatics.h", Resolved = statics });
		cpp.Includes.Add(new() { Full = moduleManager.File, Printable = "Modules/ModuleManager.h", Resolved = moduleManager });
		cpp.Includes.Add(new() { Full = ipp, Printable = "HiredGuardCommands.HiredGuardCommands.gen.ipp" });
		Dictionary<string, int> spelled = new() { [header.File] = 3, [moduleManager.File] = 4, [ipp] = 6 };

		Assert.IsNull(IWYUMode.GetGeneratedSourceRequiredLines(cpp, s_hiredGuardModule, spelled));

		cpp.GeneratedSourceNeeds = new() { [statics.File] = ipp };
		Dictionary<string, int>? required = IWYUMode.GetGeneratedSourceRequiredLines(cpp, s_hiredGuardModule, spelled);
		Assert.IsNotNull(required);
		Assert.AreEqual(1, required.Count);
		Assert.AreEqual(6, required[statics.File]);
		Assert.AreEqual(3, IWYUMode.GetRequiredIncludeAnchor(s_hiredGuardModule, required[statics.File]));

		moduleManager.SeenTransitiveIncludes.Add(statics.File);
		required = IWYUMode.GetGeneratedSourceRequiredLines(cpp, s_hiredGuardModule, spelled);
		Assert.IsNotNull(required);
		Assert.AreEqual(1, required.Count);
		Assert.AreEqual(6, required[moduleManager.File]);
	}

	private static readonly string[] s_pyUtils =
	[
		"// Copyright Epic Games, Inc. All Rights Reserved.",
		"",
		"#include \"FNPyUtils.h\"",
		"",
		"#if !UE_BUILD_SHIPPING",
		"",
		"#include \"Components/ActorComponent.h\"",
		"#include \"Engine/Engine.h\"",
		"",
		"UWorld* UFNPyUtils::FindGameWorld()",
		"{",
		"	return GEngine ? GEngine->GetCurrentPlayWorld() : nullptr;",
		"}",
		"",
		"#endif",
	];

	[TestMethod]
	public void TestIncludeInTheBlockHoldingAllCodeExcusesAnAddedInclude()
	{
		int[] blocks = IWYUMode.GetConditionalBlocks(s_pyUtils, out List<int> parents);
		CollectionAssert.AreEqual(new[] { 0, 0 }, parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(s_pyUtils, blocks, parents);
		Assert.AreEqual(1, codeBlock);
		Assert.AreEqual(1, blocks[7]);
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(blocks[7], 0, false, codeBlock, parents));
		Assert.IsTrue(IWYUMode.IsSameOrNestedBlock(codeBlock, blocks[7], parents));

		string[] codeAfter = [.. s_pyUtils, "void Foo() {}"];
		blocks = IWYUMode.GetConditionalBlocks(codeAfter, out parents);
		codeBlock = IWYUMode.GetCodeEnclosingBlock(codeAfter, blocks, parents);
		Assert.AreEqual(0, codeBlock);
		Assert.IsFalse(IWYUMode.ExcusesFromBlock(blocks[7], 0, false, codeBlock, parents));
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(0, blocks[7], true, codeBlock, parents));
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(blocks[7], blocks[6], true, codeBlock, parents));

		string[] nested = [.. s_pyUtils[..14], "#if WITH_EDITOR", "void Bar() {}", "#endif", "#endif"];
		blocks = IWYUMode.GetConditionalBlocks(nested, out parents);
		CollectionAssert.AreEqual(new[] { 0, 0, 1 }, parents);
		Assert.AreEqual(2, blocks[15]);
		codeBlock = IWYUMode.GetCodeEnclosingBlock(nested, blocks, parents);
		Assert.AreEqual(1, codeBlock);
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(blocks[7], 0, false, codeBlock, parents));
		Assert.IsFalse(IWYUMode.ExcusesFromBlock(2, 0, false, codeBlock, parents));

		string[] commentsOnly = ["// c", "#if X", "/* a", "b */", "#endif"];
		blocks = IWYUMode.GetConditionalBlocks(commentsOnly, out parents);
		Assert.AreEqual(0, IWYUMode.GetCodeEnclosingBlock(commentsOnly, blocks, parents));
	}

	private static readonly string[] s_analyticsStats =
	[
		"// Copyright Epic Games, Inc. All Rights Reserved.",
		"",
		"#pragma once",
		"",
		"#include \"Containers/UnrealString.h\"",
		"#include \"Misc/Build.h\"",
		"",
		"#define ENABLE_ANALYTICS_AUTO_SCOPE (UE_SERVER && ENABLE_STATNAMEDEVENTS && PLATFORM_USES_ANSI_STRING_FOR_EXTERNAL_PROFILING)",
		"",
		"#if GAME_ANALYTICS_PERF_TRACKING_ENABLED",
		"",
		"#include \"Containers/Ticker.h\"",
		"#include \"Misc/OutputDeviceFile.h\"",
		"",
		"struct FGameAnalyticsPerfTracker : FTSTickerObjectBase",
		"{",
		"};",
		"",
		"#endif",
	];

	[TestMethod]
	public void TestIncludeOutsideEveryConditionalIsNotExcusedByTheBlockHoldingAllCode()
	{
		int[] blocks = IWYUMode.GetConditionalBlocks(s_analyticsStats, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(s_analyticsStats, blocks, parents);
		Assert.AreEqual(1, codeBlock);
		int topLevel = blocks[4];
		int ticker = blocks[11];
		Assert.AreEqual(0, topLevel);
		Assert.AreEqual(1, ticker);
		Assert.IsFalse(IWYUMode.ExcusesFromBlock(ticker, topLevel, true, codeBlock, parents));
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(topLevel, ticker, true, codeBlock, parents));
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(topLevel, topLevel, true, codeBlock, parents));
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(ticker, topLevel, false, codeBlock, parents));

		string[] nested = [.. s_analyticsStats[..13], "#if WITH_EDITOR", "struct FInner {};", "#endif", "#endif"];
		blocks = IWYUMode.GetConditionalBlocks(nested, out parents);
		codeBlock = IWYUMode.GetCodeEnclosingBlock(nested, blocks, parents);
		Assert.AreEqual(2, codeBlock);
		Assert.IsFalse(IWYUMode.ExcusesFromBlock(2, blocks[11], true, codeBlock, parents));
		Assert.IsFalse(IWYUMode.ExcusesFromBlock(2, 0, true, codeBlock, parents));
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(blocks[11], 0, false, codeBlock, parents));
		Assert.IsTrue(IWYUMode.ExcusesFromBlock(0, blocks[11], true, codeBlock, parents));
	}

	private static readonly string[] s_delilahShop =
	[
		"// Copyright Epic Games, Inc. All Rights Reserved.",
		"",
		"#pragma once",
		"",
		"#include \"Containers/Set.h\"",
		"#include \"Containers/Ticker.h\"",
		"#include \"Delegates/Delegate.h\"",
		"#include \"Internationalization/Text.h\"",
		"#include \"McpQueryResult.h\"",
		"#include \"Misc/DateTime.h\"",
		"#include \"Misc/Optional.h\"",
		"#include \"Templates/SharedPointer.h\"",
		"#include \"UObject/WeakObjectPtrTemplates.h\"",
		"",
		"#if !UE_BUILD_SHIPPING",
		"#include \"McpProfileMockContainer.h\"",
		"#endif",
		"",
		"#include \"FortDelilahShop.generated.h\"",
		"",
		"class IConsoleVariable;",
		"class UFortMcpProfileCommonCore;",
		"struct FStorefrontOffer;",
		"",
	];

	private static List<string> UnplacedAfterInsertingForwards(IReadOnlyList<string> lines, int lastSeenIncludeBeforeCode, params string[] forwards)
	{
		List<string> newLines = [.. lines];
		IWYUMode.InsertForwardDeclarations(newLines, lastSeenIncludeBeforeCode, -1, forwards);
		int firstCodeLine = IWYUMode.GetFirstCodeLine(newLines);
		int[] blocks = IWYUMode.GetConditionalBlocks(newLines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(newLines, blocks, parents);
		List<string> unplaced = [];
		for (int line = 1; line <= newLines.Count; ++line)
		{
			if (newLines[line - 1].StartsWith("#include", System.StringComparison.Ordinal) && (line >= firstCodeLine || !IWYUMode.IsSameOrNestedBlock(codeBlock, blocks[line - 1], parents)))
			{
				unplaced.Add(newLines[line - 1]);
			}
		}
		return unplaced;
	}

	private static int ForwardDeclarationAnchor(IReadOnlyList<string> lines)
	{
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		return IWYUMode.GetForwardDeclarationAnchor(lines, blocks, IWYUMode.GetBraceDepths(lines), IWYUMode.GetFirstCodeLine(lines), IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents));
	}

	[TestMethod]
	public void TestAddedForwardDeclarationsGoBelowTheGeneratedHeader()
	{
		string[] shop = [.. s_delilahShop, "UCLASS()", "class UFortDelilahShop : public UObject", "{", "};"];
		int firstCodeLine = IWYUMode.GetFirstCodeLine(shop);
		Assert.AreEqual(s_delilahShop.Length + 1, firstCodeLine);
		int anchor = ForwardDeclarationAnchor(shop);
		Assert.AreEqual(18, anchor);

		CollectionAssert.AreEqual(new[] { "#include \"McpProfileMockContainer.h\"" }, UnplacedAfterInsertingForwards(shop, System.Math.Max(12, anchor), "struct FMcpQueryResult;"));
		CollectionAssert.AreEqual(new[] { "#include \"McpProfileMockContainer.h\"" }, UnplacedAfterInsertingForwards(shop, 12, "struct FMcpQueryResult;"));

		string[] noInclude = ["#pragma once", "#if X", "#include \"A.h\"", "#endif", "class FFoo;"];
		Assert.AreEqual(3, ForwardDeclarationAnchor(noInclude));
		string[] belowForward = ["#pragma once", "class FFoo;", "#include \"A.h\""];
		Assert.AreEqual(2, ForwardDeclarationAnchor(belowForward));
		string[] none = ["#pragma once", "void Foo();", "#include \"A.h\""];
		Assert.AreEqual(-1, ForwardDeclarationAnchor(none));
	}

	private static readonly string[] s_cellTransformer =
	[
		"// Copyright Epic Games, Inc. All Rights Reserved.",
		"",
		"#pragma once",
		"",
		"#include \"CoreMinimal.h\"",
		"#if WITH_EDITOR",
		"#include \"FNCellTransformerInstance.h\"",
		"#endif",
		"#include \"WorldPartition/WorldPartitionRuntimeCellTransformer.h\"",
		"",
		"#include \"FNCellTransformer.generated.h\"",
		"",
		"UCLASS(MinimalAPI, EditInlineNew)",
		"class UFNCellTransformer : public UWorldPartitionRuntimeCellTransformer",
		"{",
		"	GENERATED_BODY()",
		"};",
	];

	[TestMethod]
	public void TestForwardDeclarationsAddedBelowAConditionalKeepTheNextPassExcused()
	{
		int anchor = ForwardDeclarationAnchor(s_cellTransformer);
		Assert.AreEqual(10, anchor);

		string[] forwards = ["class AActor;", "class ULevel;", "template <typename T> class TSubclassOf;"];
		CollectionAssert.AreEqual(new[] { "#include \"FNCellTransformerInstance.h\"" }, UnplacedAfterInsertingForwards(s_cellTransformer, System.Math.Max(4, anchor), forwards));
		CollectionAssert.Contains(UnplacedAfterInsertingForwards(s_cellTransformer, 4, forwards), "#include \"WorldPartition/WorldPartitionRuntimeCellTransformer.h\"");
	}

	private static readonly string[] s_dynamicXpTests =
	[
		"// Copyright Epic Games, Inc. All Rights Reserved.",
		"",
		"#include \"FortDynamicXpTests.h\"",
		"",
		"#if WITH_DEV_AUTOMATION_TESTS",
		"#if WITH_SERVER_CODE",
		"",
		"#include \"DynamicXp/FortDynamicXpCalculatorData.h\"",
		"#include \"Misc/AutomationTest.h\"",
		"",
		"IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFortDynamicXpTest, \"Fort.DynamicXp\", EAutomationTestFlags::EngineFilter)",
		"bool FFortDynamicXpTest::RunTest(const FString& Parameters)",
		"{",
		"	return IDynamicXpDistributorInterface::Get() != nullptr;",
		"}",
		"",
		"#endif",
		"#endif",
	];

	// The excuse UpdateFile gives an added include with no required line through a carrier spelled in the file
	private static bool SpelledCarrierExcusesAnAddedInclude(string[] lines, string carrier)
	{
		int firstCodeLine = IWYUMode.GetFirstCodeLine(lines);
		int includeBlockCodeLine = IWYUMode.GetIncludeBlockCodeLine(lines, lines, firstCodeLine);
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		Dictionary<string, int> spelled = [];
		for (int line = 1; line <= lines.Length; ++line)
		{
			if (lines[line - 1].StartsWith("#include", System.StringComparison.Ordinal))
			{
				spelled[lines[line - 1]] = line;
			}
		}
		int addedBlock = IWYUMode.GetAddedIncludeBlock(spelled, blocks, includeBlockCodeLine);
		int carrierLine = spelled[carrier];
		return IWYUMode.IsPlacedAboveRequiredLine(0, carrierLine, 0, includeBlockCodeLine)
			&& IWYUMode.ExcusesFromBlock(blocks[carrierLine - 1], IWYUMode.GetAddedIncludeBlock(lines, blocks, 0, addedBlock), false, codeBlock, parents);
	}

	[TestMethod]
	public void TestForwardDeclarationsAddedToCodeInAConditionalKeepTheNextPassExcused()
	{
		const string Carrier = "#include \"DynamicXp/FortDynamicXpCalculatorData.h\"";
		Assert.IsTrue(SpelledCarrierExcusesAnAddedInclude(s_dynamicXpTests, Carrier));

		int anchor = ForwardDeclarationAnchor(s_dynamicXpTests);
		Assert.AreEqual(8, anchor);
		List<string> rewritten = [.. s_dynamicXpTests];
		IWYUMode.InsertForwardDeclarations(rewritten, System.Math.Max(2, anchor), -1, ["class IDynamicXpDistributorInterface;"]);

		string[] secondPass = [.. rewritten];
		Assert.AreEqual(IWYUMode.GetFirstCodeLine(s_dynamicXpTests) + rewritten.Count - s_dynamicXpTests.Length, IWYUMode.GetFirstCodeLine(secondPass));
		int[] blocks = IWYUMode.GetConditionalBlocks(secondPass, out List<int> parents);
		Assert.AreEqual(IWYUMode.GetCodeEnclosingBlock(s_dynamicXpTests, IWYUMode.GetConditionalBlocks(s_dynamicXpTests, out List<int> firstParents), firstParents), IWYUMode.GetCodeEnclosingBlock(secondPass, blocks, parents));
		Assert.IsTrue(SpelledCarrierExcusesAnAddedInclude(secondPass, Carrier));
		Assert.AreEqual(0, UnplacedAfterInsertingForwards(s_dynamicXpTests, System.Math.Max(2, anchor), "class IDynamicXpDistributorInterface;").Count);

		string[] noIncludeInBlock = ["#include \"A.h\"", "", "#if WITH_FOO", "void Foo();", "#endif"];
		Assert.AreEqual(2, ForwardDeclarationAnchor(noIncludeInBlock));
	}

	[TestMethod]
	public void TestSeenMatchingHeaderExcusesWhatItsClosureReaches()
	{
		IWYUInfo cpp = Info("LFNContentModerationDebugDraw.cpp");
		cpp.IsCpp = true;
		IWYUInfo header = Info("LFNContentModerationDebugDraw.h");
		IWYUInfo moderation = Info("LFNContentModeration.h");
		IWYUIncludeEntry seenHeader = Sees(cpp, header, "Debug/LFNContentModerationDebugDraw.h");
		IWYUIncludeEntry moderationEntry = new() { Full = moderation.File, Printable = "LFNContentModeration.h", Resolved = moderation };
		cpp.Includes.Add(moderationEntry);
		Sees(header, moderation, "LFNContentModeration.h");

		Assert.AreSame(seenHeader, IWYUMode.FindSeenMatchingHeader(cpp));
		Assert.IsNull(IWYUMode.FindSeenMatchingHeader(header));
		CollectionAssert.AreEqual(new[] { moderationEntry }, IWYUMode.GetExcusingIncludes(cpp, false));
		cpp.SeenMatchingHeader = seenHeader;
		List<IWYUIncludeEntry> excusing = IWYUMode.GetExcusingIncludes(cpp, false);
		CollectionAssert.AreEqual(new[] { moderationEntry, seenHeader }, excusing);

		IWYUMode.CalculateTransitive(header, header, header.SeenTransitiveIncludes, header.SeenTransitiveForwardDeclarations, true, true);
		Assert.IsTrue(excusing.Exists(include => include != moderationEntry && IWYUMode.SeenClosureOf(include, false)?.Contains(moderation.File) == true));

		header.RewrittenThisPass = true;
		header.SeenTransitiveIncludes.Clear();
		IWYUMode.CalculateTransitive(header, header, header.SeenTransitiveIncludes, header.SeenTransitiveForwardDeclarations, true, true);
		Assert.IsFalse(IWYUMode.SeenClosureOf(seenHeader, false)!.Contains(moderation.File));

		cpp.Includes.Add(new() { Full = header.File, Printable = "lfncontentmoderationdebugdraw.h", Resolved = header });
		Assert.IsNull(IWYUMode.FindSeenMatchingHeader(cpp));
	}

	[TestMethod]
	public void TestSeenMatchingHeaderWithoutARecordGetsItsSeenClosure()
	{
		IWYUInfo cpp = Info("CorgiPersistenceHelpers.cpp");
		cpp.IsCpp = true;
		IWYUInfo playerState = Info("PlayerState.h");
		IWYUIncludeEntry seenHeader = Sees(cpp, null, "Persistence/CorgiPersistenceHelpers.h");
		seenHeader.UnrecordedIncludes = [new() { Full = playerState.File, Printable = "GameFramework/PlayerState.h", Resolved = playerState }];
		cpp.Includes.Add(new() { Full = playerState.File, Printable = "GameFramework/PlayerState.h", Resolved = playerState });

		cpp.SeenMatchingHeader = IWYUMode.FindSeenMatchingHeader(cpp);
		Assert.AreSame(seenHeader, cpp.SeenMatchingHeader);
		IWYUMode.CalculateUnrecordedSeenClosures(cpp, false);
		Assert.IsTrue(IWYUMode.SeenClosureOf(seenHeader, false)?.Contains(playerState.File) == true);
	}

	// The placement UpdateFile gives an add whose every use sits in the branches conditionLines open
	private static IWYUMode.ConditionalIncludePlacement PlaceConditionalAdd(string[] lines, int[] conditionLines, int requiredBeforeLine = 0)
	{
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		int includeBlockCodeLine = IWYUMode.GetIncludeBlockCodeLine(lines, lines, IWYUMode.GetFirstCodeLine(lines));
		IWYUMode.ConditionElement[]? chain = IWYUMode.GetConditionChain(lines, blocks, parents, codeBlock, conditionLines);
		Assert.IsNotNull(chain);
		Assert.AreNotEqual(0, chain.Length);
		Dictionary<string, IWYUMode.ConditionalIncludeBranch> branches = IWYUMode.GetConditionalIncludeBranches(lines, blocks, parents, codeBlock, includeBlockCodeLine);
		return IWYUMode.GetConditionalIncludePlacement(lines, blocks, parents, chain, branches, requiredBeforeLine, 0);
	}

	// The text after writing the adds, the ones going after the first include block after old line index lastInclude
	private static string[] WriteConditionalAdds(string[] lines, int lastInclude, params (string Line, IWYUMode.ConditionalIncludePlacement Placement)[] adds)
	{
		List<string> result = [.. lines];
		foreach ((int anchor, List<string> added) in IWYUMode.GetConditionalIncludeLines(adds).OrderByDescending(pair => pair.Key == IWYUMode.AfterIncludeBlockAnchor ? lastInclude : pair.Key))
		{
			result.InsertRange((anchor == IWYUMode.AfterIncludeBlockAnchor ? lastInclude : anchor) + 1, added);
		}
		return [.. result];
	}

	// The add at addIndex of the written text sits in the branch its shifted condition lines select, so a second run places it in place
	private static void AssertConditionalAddStable(string[] written, int addIndex, int[] conditionLines)
	{
		IWYUMode.ConditionalIncludePlacement placement = PlaceConditionalAdd(written, conditionLines);
		int[] blocks = IWYUMode.GetConditionalBlocks(written, out _);
		Assert.AreEqual(addIndex, placement.Anchor);
		Assert.AreEqual(blocks[addIndex], placement.Block);
		Assert.AreEqual(0, placement.Opened.Length);
	}

	// The add's condition is the file's own #ifndef X #define X default below the include block, so a group there would read X undefined
	[TestMethod]
	public void ConditionChainIsUnstableAboveItsMacroDefinition()
	{
		string[] lines =
		[
			"#pragma once",
			"#include \"Trace/Trace.h\"",
			"#ifndef ORATOR_TRACE_ENABLED",
			"\t#define ORATOR_TRACE_ENABLED (UE_TRACE_ENABLED && !IS_PROGRAM)",
			"#endif",
			"enum class EOratorEventType : uint8;",
			"#if ORATOR_TRACE_ENABLED",
			"void Trace(const FString& Text = FString());",
			"#endif",
		];
		IWYUMode.ConditionalIncludePlacement placement = PlaceConditionalAdd(lines, [7]);
		Assert.AreEqual(IWYUMode.AfterIncludeBlockAnchor, placement.Anchor);
		Assert.IsFalse(IWYUMode.IsConditionChainStableFrom(lines, placement.Chain, 1, 7));
		Assert.IsTrue(IWYUMode.IsConditionChainStableFrom(lines, placement.Chain, 4, 7));
	}

	[TestMethod]
	public void ConditionChainIsUnstableAboveALaterInclude()
	{
		string[] lines =
		[
			"#include \"Juno.h\"",
			"#if WITH_RPC_REGISTRY",
			"#include \"HttpServerRequest.h\"",
			"#endif",
			"#include \"Engine/World.h\"",
			"void Register();",
			"#if WITH_CHEAT_MANAGER",
			"void Cheat();",
			"#endif",
		];
		IWYUMode.ConditionalIncludePlacement placement = PlaceConditionalAdd(lines, [7]);
		Assert.IsFalse(IWYUMode.IsConditionChainStableFrom(lines, placement.Chain, 0, 7));
		Assert.IsTrue(IWYUMode.IsConditionChainStableFrom(lines, placement.Chain, 4, 7));
		Assert.IsTrue(IWYUMode.IsConditionChainStableFrom(["#include \"A.h\"", "#define OTHER 1", "#if WITH_CHEAT_MANAGER", "#endif"], placement.Chain, 0, 3));
	}

	private static readonly string[] s_editorRefresh =
	[
		"#include \"Widget.h\"",
		"#include \"Engine/World.h\"",
		"#if WITH_EDITOR",
		"#include \"Editor/EditorEngine.h\"",
		"#endif",
		"",
		"void UWidget::Refresh()",
		"{",
		"#if  WITH_EDITOR // editor only",
		"	GEditor->RedrawAllViewports();",
		"#endif",
		"}",
	];

	[TestMethod]
	public void TestConditionalAddGoesIntoTheMatchingBranch()
	{
		IWYUMode.ConditionalIncludePlacement placement = PlaceConditionalAdd(s_editorRefresh, [9]);
		Assert.AreEqual(3, placement.Anchor);
		Assert.AreEqual(0, placement.Opened.Length);
		Assert.AreEqual(IWYUMode.GetConditionalBlocks(s_editorRefresh)[3], placement.Block);
		CollectionAssert.AreEqual(new[] { "#include \"UnrealEdGlobals.h\"" }, IWYUMode.GetConditionalIncludeLines([("#include \"UnrealEdGlobals.h\"", placement)])[3]);

		string[] written = WriteConditionalAdds(s_editorRefresh, 1, ("#include \"UnrealEdGlobals.h\"", placement));
		Assert.AreEqual("#include \"UnrealEdGlobals.h\"", written[4]);
		Assert.AreEqual("#endif", written[5]);
		AssertConditionalAddStable(written, 4, [10]);
	}

	[TestMethod]
	public void TestConditionalAddWithoutAMatchingBranchOpensAGroupAfterTheIncludeBlock()
	{
		string[] lines =
		[
			"#include \"Widget.h\"",
			"#include \"Engine/World.h\"",
			"",
			"void UWidget::Refresh()",
			"{",
			"#if WITH_EDITOR",
			"	GEditor->RedrawAllViewports();",
			"#endif",
			"}",
		];
		IWYUMode.ConditionalIncludePlacement placement = PlaceConditionalAdd(lines, [6]);
		Assert.AreEqual(IWYUMode.AfterIncludeBlockAnchor, placement.Anchor);
		Assert.AreEqual(1, placement.Opened.Length);
		CollectionAssert.AreEqual(new[] { "", "#if WITH_EDITOR", "#include \"Editor/EditorEngine.h\"", "#include \"UnrealEdGlobals.h\"", "#endif" },
			IWYUMode.GetConditionalIncludeLines([("#include \"UnrealEdGlobals.h\"", placement), ("#include \"Editor/EditorEngine.h\"", placement)])[IWYUMode.AfterIncludeBlockAnchor]);

		string[] written = WriteConditionalAdds(lines, 1, ("#include \"UnrealEdGlobals.h\"", placement), ("#include \"Editor/EditorEngine.h\"", placement));
		AssertConditionalAddStable(written, 5, [11]);
		Assert.AreEqual("#include \"Editor/EditorEngine.h\"", written[4]);
	}

	[TestMethod]
	public void TestConditionalAddInAnElseBranchOpensTheWholeGroup()
	{
		string[] lines =
		[
			"#include \"Widget.h\"",
			"",
			"void UWidget::Refresh()",
			"{",
			"#if WITH_EDITOR",
			"	RedrawEditor();",
			"#if WITH_EDITORONLY_DATA",
			"	RedrawData();",
			"#endif",
			"#else /* game */",
			"	RedrawGame();",
			"#endif",
			"}",
		];
		IWYUMode.ConditionalIncludePlacement placement = PlaceConditionalAdd(lines, [10]);
		CollectionAssert.AreEqual(new[] { "", "#if !WITH_EDITOR", "#include \"GameRedraw.h\"", "#endif" },
			IWYUMode.GetConditionalIncludeLines([("#include \"GameRedraw.h\"", placement)])[IWYUMode.AfterIncludeBlockAnchor]);

		string[] written = WriteConditionalAdds(lines, 0, ("#include \"GameRedraw.h\"", placement));
		AssertConditionalAddStable(written, 3, [14]);
		Assert.AreNotEqual(IWYUMode.GetConditionChainKey(PlaceConditionalAdd(written, [9]).Chain), placement.Key);

		string[] elif = ["#if A", "#elif B", "#if C", "#endif", "#elif  D", "#else", "#endif"];
		CollectionAssert.AreEqual(new[] { "#if A", "#elif B", "#elif D", "#else" }, IWYUMode.GetBranchDirectives(elif, 5));
		CollectionAssert.AreEqual(new[] { "#if C" }, IWYUMode.GetBranchDirectives(elif, 2));
		Assert.IsNull(IWYUMode.GetBranchDirectives(elif, 3));
	}

	// A use in the #else of #if !WITH_EDITOR goes into the file's #if WITH_EDITOR include block
	[TestMethod]
	public void TestConditionalAddInTheElseOfANegatedIfIsTheIfItSelects()
	{
		string[] lines =
		[
			"#include \"Widget.h\"",
			"",
			"#if WITH_EDITOR",
			"#include \"EditorStyle.h\"",
			"#endif",
			"",
			"void UWidget::Refresh()",
			"{",
			"#if !WITH_EDITOR",
			"	RedrawGame();",
			"#else",
			"	GEditor->Redraw();",
			"#endif",
			"}",
		];
		IWYUMode.ConditionalIncludePlacement placement = PlaceConditionalAdd(lines, [11]);
		Assert.AreEqual(0, placement.Opened.Length);
		Assert.AreEqual(IWYUMode.GetConditionalBlocks(lines, out _)[3], placement.Block);

		string[] unopened = [.. lines[0..2], .. lines[5..]];
		placement = PlaceConditionalAdd(unopened, [8]);
		CollectionAssert.AreEqual(new[] { "", "#if WITH_EDITOR", "#include \"Editor/EditorEngine.h\"", "#endif" },
			IWYUMode.GetConditionalIncludeLines([("#include \"Editor/EditorEngine.h\"", placement)])[IWYUMode.AfterIncludeBlockAnchor]);

		CollectionAssert.AreEqual(new[] { "#ifndef A" }, IWYUMode.GetSelectingDirectives(["#ifdef A", "#else"]));
		CollectionAssert.AreEqual(new[] { "#ifdef A" }, IWYUMode.GetSelectingDirectives(["#ifndef A", "#else"]));
		CollectionAssert.AreEqual(new[] { "#if defined(A)" }, IWYUMode.GetSelectingDirectives(["#if !defined(A)", "#else"]));
		CollectionAssert.AreEqual(new[] { "#if !A" }, IWYUMode.GetSelectingDirectives(["#if A", "#else"]));
		CollectionAssert.AreEqual(new[] { "#if !(A && B)" }, IWYUMode.GetSelectingDirectives(["#if A && B", "#else"]));
		CollectionAssert.AreEqual(new[] { "#if !(!A || B)" }, IWYUMode.GetSelectingDirectives(["#if !A || B", "#else"]));
		CollectionAssert.AreEqual(new[] { "#if A", "#elif B", "#else" }, IWYUMode.GetSelectingDirectives(["#if A", "#elif B", "#else"]));
	}

	[TestMethod]
	public void TestConditionalAddIgnoresABranchEnclosingAllCode()
	{
		string[] lines =
		[
			"#pragma once",
			"",
			"#if WITH_EDITOR",
			"",
			"#include \"EditorWidget.h\"",
			"",
			"class FEditorWidget",
			"{",
			"#if WITH_EDITORONLY_DATA",
			"	FEditorData Data;",
			"#endif",
			"};",
			"",
			"#endif",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		Assert.AreEqual(0, IWYUMode.GetConditionChain(lines, blocks, parents, codeBlock, [3])!.Length);
		IWYUMode.ConditionElement[]? chain = IWYUMode.GetConditionChain(lines, blocks, parents, codeBlock, [3, 9]);
		Assert.AreEqual(1, chain!.Length);
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITORONLY_DATA" }, chain[0].Directives);
		int includeBlockCodeLine = IWYUMode.GetIncludeBlockCodeLine(lines, lines, IWYUMode.GetFirstCodeLine(lines));
		Assert.AreEqual(0, IWYUMode.GetConditionalIncludeBranches(lines, blocks, parents, codeBlock, includeBlockCodeLine).Count);
		Assert.IsNull(IWYUMode.GetConditionChain(lines, blocks, parents, codeBlock, [9, 3]));
	}

	[TestMethod]
	public void TestConditionalAddSharesTheChainOfSeparateBlocks()
	{
		string[] lines =
		[
			"#include \"FortGameMode.h\"",
			"",
			"#if WITH_EDITOR",
			"#include \"Editor.h\"",
			"#endif",
			"",
			"void A()",
			"{",
			"#if WITH_EDITOR",
			"	GEditor->Tick();",
			"#endif",
			"}",
			"",
			"void B()",
			"{",
			"#if WITH_EDITOR",
			"	GEditor->Tick();",
			"#else",
			"	Tick();",
			"#endif",
			"}",
			"",
			"#if !UE_BUILD_SHIPPING",
			"void C() {}",
			"#endif",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		IWYUMode.ConditionElement[]? chain = IWYUMode.GetAddConditionChain(lines, blocks, parents, codeBlock, [], [[9], [16]], out int lastConditionLine);
		Assert.AreEqual(1, chain!.Length);
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITOR" }, chain[0].Directives);
		Assert.AreEqual(16, lastConditionLine);
		Assert.IsNull(IWYUMode.GetAddConditionChain(lines, blocks, parents, codeBlock, [], [[9], [23]], out lastConditionLine));
		Assert.AreEqual(0, lastConditionLine);
		Assert.IsNull(IWYUMode.GetAddConditionChain(lines, blocks, parents, codeBlock, [], [[9], []], out _));
		Assert.IsNull(IWYUMode.GetAddConditionChain(lines, blocks, parents, codeBlock, [], [[9], [18]], out _));
		chain = IWYUMode.GetAddConditionChain(lines, blocks, parents, codeBlock, [9], [[9]], out lastConditionLine);
		Assert.AreEqual(9, lastConditionLine);
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITOR" }, chain![0].Directives);
	}

	[TestMethod]
	public void TestConditionalAddSharesTheLeadingChainOfDifferingBlocks()
	{
		string[] lines =
		[
			"#include \"FortGameMode.h\"",
			"",
			"void A()",
			"{",
			"#if WITH_EDITOR",
			"	GEditor->Tick();",
			"#endif",
			"}",
			"",
			"void B()",
			"{",
			"#if WITH_EDITOR",
			"#if WITH_TOOLS",
			"	GEditor->Tick();",
			"#endif",
			"#endif",
			"}",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		IWYUMode.ConditionElement[]? chain = IWYUMode.GetAddConditionChain(lines, blocks, parents, codeBlock, [], [[5], [12, 13]], out int lastConditionLine);
		Assert.AreEqual(1, chain!.Length);
		CollectionAssert.AreEqual(new[] { "#if WITH_EDITOR" }, chain[0].Directives);
		Assert.AreEqual(12, lastConditionLine);
		chain = IWYUMode.GetAddConditionChain(lines, blocks, parents, codeBlock, [], [[12, 13], [12, 13]], out lastConditionLine);
		Assert.AreEqual(2, chain!.Length);
		Assert.AreEqual(13, lastConditionLine);
	}

	[TestMethod]
	public void TestUnconditionalAddKeepsItsPlacement()
	{
		Assert.AreEqual(0, new IWYUIncludeEntry().ConditionLines.Length);
		int[] blocks = IWYUMode.GetConditionalBlocks(s_editorRefresh, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(s_editorRefresh, blocks, parents);
		Assert.AreEqual(0, IWYUMode.GetConditionChain(s_editorRefresh, blocks, parents, codeBlock, [])!.Length);
		Assert.IsNull(IWYUMode.GetConditionChain(s_editorRefresh, blocks, parents, codeBlock, [6]));
		Assert.IsNull(IWYUMode.GetConditionChain(s_editorRefresh, blocks, parents, codeBlock, [s_editorRefresh.Length + 1]));
	}

	[TestMethod]
	public void TestConditionalAddRequiredAboveItsBranchOpensAGroupAtItsAnchor()
	{
		IWYUMode.ConditionalIncludePlacement placement = PlaceConditionalAdd(s_editorRefresh, [9], 3);
		Assert.AreEqual(1, placement.Anchor);
		Assert.AreEqual(1, placement.Opened.Length);
		string[] written = WriteConditionalAdds(s_editorRefresh, 1, ("#include \"UnrealEdGlobals.h\"", placement));
		CollectionAssert.AreEqual(new[] { "", "#if WITH_EDITOR", "#include \"UnrealEdGlobals.h\"", "#endif" }, written[2..6]);

		Assert.AreEqual(3, PlaceConditionalAdd(s_editorRefresh, [9], 6).Anchor);
	}

	[TestMethod]
	public void TestConditionalAddJoinsTheSameConditionBranchAboveTheGeneratedInclude()
	{
		// An include used only under WITH_EDITOR joins the WITH_EDITOR branch holding the include that excuses it
		string[] lines =
		[
			"// Copyright Epic Games, Inc. All Rights Reserved.",
			"",
			"#include \"Data/CorgiModSlotUIDataRow.h\"",
			"",
			"#if WITH_EDITOR",
			"#include \"Weapons/Data/FortWeaponModItemDefinition.h\"",
			"#endif",
			"",
			"#include UE_INLINE_GENERATED_CPP_BY_NAME(CorgiModSlotUIDataRow)",
			"#include \"NativeGameplayTags.h\"",
			"",
			"#define LOCTEXT_NAMESPACE \"FCorgiModSlotUIDataRow\"",
			"",
			"#if WITH_EDITOR",
			"EDataValidationResult FCorgiModSlotUIDataRow::IsDataValid(FDataValidationContext& Context) const",
			"{",
			"	return EDataValidationResult::Valid;",
			"}",
			"#endif",
			"",
			"#undef LOCTEXT_NAMESPACE",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		int codeBlock = IWYUMode.GetCodeEnclosingBlock(lines, blocks, parents);
		Assert.AreEqual(blocks[14], codeBlock);
		Assert.IsFalse(IWYUMode.ExcusesFromBlock(blocks[5], 0, false, codeBlock, parents));
		Assert.IsTrue(IsBranchActiveForUse(lines, 5, 14));

		// An #undef of the condition between the two branches leaves the include block's branch apart from the code's
		Assert.IsFalse(IsBranchActiveForUse([.. lines[..11], "#undef WITH_EDITOR", .. lines[11..]], 5, 15));

		// The include block's !UE_BUILD_SHIPPING branch supplies a use under !UE_BUILD_SHIPPING && !UE_SERVER, but not the reverse
		string[] stricterUse = [.. lines];
		stricterUse[4] = "#if !UE_BUILD_SHIPPING";
		stricterUse[13] = "#if !UE_BUILD_SHIPPING && (!UE_SERVER)";
		Assert.IsTrue(IsBranchActiveForUse(stricterUse, 5, 14));
		string[] looserUse = [.. lines];
		looserUse[4] = "#if !UE_BUILD_SHIPPING && !UE_SERVER";
		looserUse[13] = "#if !UE_BUILD_SHIPPING";
		Assert.IsFalse(IsBranchActiveForUse(looserUse, 5, 14));
		string[] eitherUse = [.. stricterUse];
		eitherUse[13] = "#if !UE_BUILD_SHIPPING || !UE_SERVER";
		Assert.IsFalse(IsBranchActiveForUse(eitherUse, 5, 14));
		string[] otherUse = [.. lines];
		otherUse[4] = "#if WITH_EDITORONLY_DATA";
		Assert.IsFalse(IsBranchActiveForUse(otherUse, 5, 14));
	}

	[TestMethod]
	public void TestBranchIncludeSuppliesUsesInSeparatelyNestedBranchesOfItsCondition()
	{
		// Uses under two separate WITH_EDITOR chains, one nested in UE_ENABLE_DEBUG_DRAWING, are supplied by the include block's WITH_EDITOR branch
		string[] lines =
		[
			"#include \"AI/Navigation/HeightMap/NavigationHeightMapRenderingComponent.h\"",
			"",
			"#if WITH_EDITOR",
			"#include \"EditorViewportClient.h\"",
			"#endif",
			"",
			"#if WITH_EDITOR",
			"void A() { GEditor->RedrawAllViewports(); }",
			"#endif",
			"",
			"#if UE_ENABLE_DEBUG_DRAWING",
			"void B() {",
			"#if WITH_EDITOR",
			"	GEditor->RedrawAllViewports();",
			"#endif",
			"}",
			"#endif",
		];
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		IWYUMode.ConditionElement[]? chain = IWYUMode.GetBlockConditionChain(lines, blocks, parents, blocks[3], out int openingLine);
		Assert.IsNotNull(chain);
		int[][] useChains = [[7], [11, 13]];
		Assert.IsNull(IWYUMode.GetAddConditionChain(lines, blocks, parents, 0, WhyIncludeLibrary.GetCommonConditionPrefix(useChains), useChains, out _));
		Assert.IsTrue(IWYUMode.IsConditionImpliedByEveryUse(lines, blocks, parents, chain, openingLine, useChains));

		// A use outside WITH_EDITOR, or an unconditional one, is not supplied by the branch
		Assert.IsFalse(IWYUMode.IsConditionImpliedByEveryUse(lines, blocks, parents, chain, openingLine, [[7], [11]]));
		Assert.IsFalse(IWYUMode.IsConditionImpliedByEveryUse(lines, blocks, parents, chain, openingLine, [[7], []]));
	}

	static bool IsBranchActiveForUse(string[] lines, int branchLine, int useConditionLine)
	{
		int[] blocks = IWYUMode.GetConditionalBlocks(lines, out List<int> parents);
		IWYUMode.ConditionElement[]? chain = IWYUMode.GetBlockConditionChain(lines, blocks, parents, blocks[branchLine], out int openingLine);
		IWYUMode.ConditionElement[]? useChain = IWYUMode.GetAddConditionChain(lines, blocks, parents, 0, [useConditionLine], [], out int lastConditionLine);
		Assert.IsNotNull(chain);
		Assert.IsNotNull(useChain);
		return IWYUMode.IsConditionImpliedByUse(lines, chain, openingLine, useChain, lastConditionLine);
	}
}
