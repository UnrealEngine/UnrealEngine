// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildTool;

public class AnimationValidation : ModuleRules
{
	public AnimationValidation(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"DataValidation",
				"Engine",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AssetRegistry",
				"EditorSubsystem",
				"Json",
				"JsonUtilities",
				"JsonUtilitiesEditor",
				"Projects",
				"UnrealEd",
			}
		);

		// The catalogues compile in: every Docs/Catalogue/<Type>.catalogue.json becomes <Type>.catalogue.h (its rules as
		// constants) and a part of AnimationValidationCatalogues.inl (the definitions and the catalogue data), written to
		// the module's generated-code directory whenever the makefile is built. Listing the files as external
		// dependencies makes a catalogue edit invalidate the makefile, so the generated code is never stale
		DirectoryReference CatalogueDirectory = DirectoryReference.Combine(new DirectoryReference(PluginDirectory), "Docs", "Catalogue");
		foreach (FileReference CatalogueFile in AnimationValidationCatalogueGenerator.FindCatalogueFiles(CatalogueDirectory))
		{
			ExternalDependencies.Add(CatalogueFile.FullName);
		}

		// An installed engine ships the generated catalogues but not Docs/Catalogue, so it keeps them as they are: generating
		// there would empty them. The entry stays registered, as it puts the generated directory on the include path
		bool bGenerate = !Target.bIsEngineInstalled;
		Action<ILogger, DirectoryReference> GenerateCatalogues = (Logger, OutputDirectory) =>
		{
			if (bGenerate)
			{
				AnimationValidationCatalogueGenerator.Generate(Logger, OutputDirectory, CatalogueDirectory, "ANIMATIONVALIDATION_API");
			}
		};
		GenerateHeaderFuncs.Add(("Catalogue", GenerateCatalogues));
	}
}

/// <summary>
/// Compiles rule catalogues (Docs/Catalogue/<Type>.catalogue.json) into C++: a header per catalogue with its rules as
/// constants (UE::AnimationValidation::Rules::<Type>_nnnn) and one inline file with their definitions, each catalogue's
/// data and UE::AnimationValidation::Catalogue::GetCatalogues, included once by the module. The generator reads what the
/// engine needs (the class, the parent, per rule the id, severity and applicability) plus the title and rule text for the
/// doc comments; every other field of the format is for people. A project module with catalogues of its own can call
/// Generate from its Build.cs with its own directory and export macro.
/// </summary>
public static class AnimationValidationCatalogueGenerator
{
	const string CatalogueFileSuffix = ".catalogue.json";
	const string HeaderFileSuffix = ".catalogue.h";
	const string DefinitionsFileName = "AnimationValidationCatalogues.inl";
	static readonly string[] Severities = { "Error", "Warning", "Info" };
	// The asset class name without its prefix: it opens every generated identifier, so it must start a C++ identifier
	static readonly Regex TypeNamePattern = new Regex("^[A-Z][A-Za-z0-9]+$");

	/// <summary>The catalogue files of a directory, sorted by name; none when the directory does not exist.</summary>
	public static IReadOnlyList<FileReference> FindCatalogueFiles(DirectoryReference CatalogueDirectory)
	{
		if (!DirectoryReference.Exists(CatalogueDirectory))
		{
			return Array.Empty<FileReference>();
		}

		return DirectoryReference.EnumerateFiles(CatalogueDirectory, "*" + CatalogueFileSuffix).OrderBy(File => File.GetFileName(), StringComparer.Ordinal).ToList();
	}

	/// <summary>Writes the header per catalogue and the definitions file into OutputDirectory, touching only what changed.</summary>
	public static void Generate(ILogger Logger, DirectoryReference OutputDirectory, DirectoryReference CatalogueDirectory, string ApiMacro)
	{
		List<Catalogue> Catalogues = FindCatalogueFiles(CatalogueDirectory).Select(Catalogue.Read).ToList();

		HashSet<FileReference> Written = new HashSet<FileReference>();
		foreach (Catalogue Entry in Catalogues)
		{
			FileReference Header = FileReference.Combine(OutputDirectory, Entry.Name + HeaderFileSuffix);
			Write(Logger, Header, RenderHeader(Entry, ApiMacro));
			Written.Add(Header);
		}
		Write(Logger, FileReference.Combine(OutputDirectory, DefinitionsFileName), RenderDefinitions(Catalogues));

		// The header of a catalogue that no longer exists would keep its rules compiling
		foreach (FileReference Stale in DirectoryReference.EnumerateFiles(OutputDirectory, "*" + HeaderFileSuffix).Where(File => !Written.Contains(File)).ToList())
		{
			System.IO.File.Delete(Stale.FullName);
			Logger.LogDebug("Deleted the stale catalogue header {File}", Stale);
		}
	}

	static void Write(ILogger Logger, FileReference File, string Contents)
	{
		if (FileReference.WriteAllTextIfDifferent(File, Contents))
		{
			Logger.LogDebug("Generated {File}", File);
		}
	}

	class Rule
	{
		public string Id = "";
		// <Type>_nnnn, the C++ name
		public string Identifier = "";
		public string Severity = "";
		public string Title = "";
		public string Text = "";
		public List<string> AppliesTo = new List<string>();
		public List<string> NotApplicableTo = new List<string>();
	}

	class Catalogue
	{
		public string Name = "";
		public string FileName = "";
		public string AssetClass = "";
		public bool bAppliesToSubclasses = true;
		public string ParentCatalogue = "";
		public List<Rule> Rules = new List<Rule>();

		public static Catalogue Read(FileReference File)
		{
			Catalogue Result = new Catalogue();
			Result.FileName = File.GetFileName();
			Result.Name = Result.FileName.Substring(0, Result.FileName.Length - CatalogueFileSuffix.Length);
			if (!TypeNamePattern.IsMatch(Result.Name))
			{
				throw new BuildException("{0}: a catalogue is named <Type>.catalogue.json with <Type> the asset class name without its prefix ({1})", File, TypeNamePattern);
			}

			JsonObject Json;
			try
			{
				Json = JsonObject.Read(File);
			}
			catch (Exception Exception)
			{
				throw new BuildException(Exception, "{0}: cannot read the catalogue: {1}", File, Exception.Message);
			}

			if (!Json.TryGetStringField("assetClass", out string? AssetClass) || AssetClass.Length == 0)
			{
				throw new BuildException("{0}: assetClass is missing", File);
			}
			Result.AssetClass = AssetClass;
			if (Json.TryGetBoolField("bAppliesToSubclasses", out bool bAppliesToSubclasses))
			{
				Result.bAppliesToSubclasses = bAppliesToSubclasses;
			}
			if (Json.TryGetStringField("parentCatalogue", out string? ParentCatalogue))
			{
				Result.ParentCatalogue = ParentCatalogue;
			}

			// Ids are <TYPE>-nnnn after the catalogue's name, so the C++ name <Type>_nnnn is unique across catalogues
			string IdPrefix = Result.Name.ToUpperInvariant() + "-";
			HashSet<string> Ids = new HashSet<string>(StringComparer.Ordinal);
			if (Json.TryGetObjectArrayField("rules", out JsonObject[]? RuleObjects))
			{
				foreach (JsonObject RuleObject in RuleObjects)
				{
					Rule Rule = new Rule();
					if (!RuleObject.TryGetStringField("id", out string? Id) || !Id.StartsWith(IdPrefix, StringComparison.Ordinal) || Id.Length == IdPrefix.Length || !Id.Substring(IdPrefix.Length).All(Char.IsAsciiDigit))
					{
						throw new BuildException("{0}: rule id '{1}' is not of the form {2}nnnn", File, Id ?? "", IdPrefix);
					}
					if (!Ids.Add(Id))
					{
						throw new BuildException("{0}: rule id {1} is listed twice", File, Id);
					}
					Rule.Id = Id;
					Rule.Identifier = Result.Name + "_" + Id.Substring(IdPrefix.Length);

					if (!RuleObject.TryGetStringField("severity", out string? Severity) || !Severities.Contains(Severity))
					{
						throw new BuildException("{0}: rule {1} has severity '{2}'; expected one of {3}", File, Id, Severity ?? "", String.Join(", ", Severities));
					}
					Rule.Severity = Severity;

					if (RuleObject.TryGetStringField("title", out string? Title))
					{
						Rule.Title = Title;
					}
					if (RuleObject.TryGetStringField("rule", out string? Text))
					{
						Rule.Text = Text;
					}
					if (RuleObject.TryGetStringArrayField("appliesTo", out string[]? AppliesTo))
					{
						Rule.AppliesTo.AddRange(AppliesTo);
					}
					if (RuleObject.TryGetObjectArrayField("notApplicableTo", out JsonObject[]? Exclusions))
					{
						foreach (JsonObject Exclusion in Exclusions)
						{
							if (!Exclusion.TryGetStringField("assetClass", out string? ExcludedClass) || ExcludedClass.Length == 0)
							{
								throw new BuildException("{0}: rule {1} has a notApplicableTo entry without an assetClass", File, Id);
							}
							Rule.NotApplicableTo.Add(ExcludedClass);
						}
					}

					Result.Rules.Add(Rule);
				}
			}

			return Result;
		}
	}

	// One line of plain ASCII, so a title or rule text can sit in a line comment
	static string CommentText(string Text)
	{
		StringBuilder Builder = new StringBuilder(Text.Length);
		foreach (char Character in Text.Replace("\r", " ").Replace("\n", " "))
		{
			Builder.Append(Character < 32 || Character > 126 ? '?' : Character);
		}

		return Builder.ToString().Trim();
	}

	// A C++ string literal body; the catalogue's paths and ids carry neither quotes nor backslashes, this keeps it so
	static string Literal(string Text)
	{
		return Text.Replace("\\", "\\\\").Replace("\"", "\\\"");
	}

	static string RenderHeader(Catalogue Entry, string ApiMacro)
	{
		StringBuilder Out = new StringBuilder();
		Out.AppendLine("// Copyright Epic Games, Inc. All Rights Reserved.");
		Out.AppendLine();
		Out.AppendLine($"// Generated by AnimationValidation.Build.cs from Docs/Catalogue/{Entry.FileName}; do not edit. A change to the");
		Out.AppendLine("// catalogue regenerates this file on the next build.");
		Out.AppendLine();
		Out.AppendLine("#pragma once");
		Out.AppendLine();
		Out.AppendLine("#include \"AnimationValidationCatalogue.h\"");
		Out.AppendLine("#include \"AnimationValidationRule.h\"");
		Out.AppendLine();
		Out.AppendLine($"#define UE_API {ApiMacro}");
		Out.AppendLine();
		Out.AppendLine("namespace UE::AnimationValidation::Rules");
		Out.AppendLine("{");
		Out.AppendLine($"\t// The {Entry.Name} catalogue's rules, reported through UE::AnimationValidation::Report at the severity each row states");
		foreach (Rule Rule in Entry.Rules)
		{
			Out.AppendLine();
			Out.AppendLine($"\t// {Rule.Id} ({Rule.Severity}): {CommentText(Rule.Title)}");
			if (Rule.Text.Length > 0)
			{
				Out.AppendLine($"\t// {CommentText(Rule.Text)}");
			}
			Out.AppendLine($"\textern UE_API const FAnimationValidationRule {Rule.Identifier};");
		}
		Out.AppendLine("}");
		Out.AppendLine();
		Out.AppendLine("#undef UE_API");

		return Out.ToString();
	}

	static string RenderDefinitions(List<Catalogue> Catalogues)
	{
		StringBuilder Out = new StringBuilder();
		Out.AppendLine("// Copyright Epic Games, Inc. All Rights Reserved.");
		Out.AppendLine();
		Out.AppendLine("// Generated by AnimationValidation.Build.cs from the catalogues under Docs/Catalogue; do not edit. Included once, by");
		Out.AppendLine("// AnimationValidationCatalogues.cpp: the rule constants, each catalogue's data and the list GetCatalogues returns.");
		Out.AppendLine();
		Out.AppendLine("#include \"AnimationValidationCatalogue.h\"");
		Out.AppendLine("#include \"AnimationValidationRule.h\"");
		foreach (Catalogue Entry in Catalogues)
		{
			Out.AppendLine($"#include \"{Entry.Name}{HeaderFileSuffix}\"");
		}
		Out.AppendLine("#include \"Containers/Array.h\"");
		Out.AppendLine("#include \"Containers/ArrayView.h\"");
		Out.AppendLine("#include \"UObject/NameTypes.h\"");
		Out.AppendLine();

		Out.AppendLine("namespace UE::AnimationValidation::Rules");
		Out.AppendLine("{");
		bool bFirstCatalogue = true;
		foreach (Catalogue Entry in Catalogues)
		{
			if (!bFirstCatalogue)
			{
				Out.AppendLine();
			}
			bFirstCatalogue = false;
			foreach (Rule Rule in Entry.Rules)
			{
				Out.AppendLine($"\tconst FAnimationValidationRule {Rule.Identifier}{{ FName(\"{Literal(Rule.Id)}\"), FName(\"{Literal(Entry.Name)}\"), EAnimationValidationRuleSeverity::{Rule.Severity} }};");
			}
		}
		Out.AppendLine("}");
		Out.AppendLine();

		Out.AppendLine("namespace UE::AnimationValidation::Catalogue");
		Out.AppendLine("{");
		Out.AppendLine("\tnamespace");
		Out.AppendLine("\t{");
		foreach (Catalogue Entry in Catalogues)
		{
			Out.AppendLine($"\t\tFAnimationValidationCatalogue Make{Entry.Name}Catalogue()");
			Out.AppendLine("\t\t{");
			Out.AppendLine("\t\t\tFAnimationValidationCatalogue Result;");
			Out.AppendLine($"\t\t\tResult.AssetClass = TEXT(\"{Literal(Entry.AssetClass)}\");");
			Out.AppendLine($"\t\t\tResult.bAppliesToSubclasses = {(Entry.bAppliesToSubclasses ? "true" : "false")};");
			if (Entry.ParentCatalogue.Length > 0)
			{
				Out.AppendLine($"\t\t\tResult.ParentCatalogue = TEXT(\"{Literal(Entry.ParentCatalogue)}\");");
			}
			Out.AppendLine($"\t\t\tResult.Rules.Reserve({Entry.Rules.Count});");
			foreach (Rule Rule in Entry.Rules)
			{
				Out.AppendLine("\t\t\t{");
				Out.AppendLine("\t\t\t\tFAnimationValidationRuleEntry& Rule = Result.Rules.AddDefaulted_GetRef();");
				Out.AppendLine($"\t\t\t\tRule.Id = TEXT(\"{Literal(Rule.Id)}\");");
				Out.AppendLine($"\t\t\t\tRule.Severity = EAnimationValidationRuleSeverity::{Rule.Severity};");
				foreach (string ClassPath in Rule.AppliesTo)
				{
					Out.AppendLine($"\t\t\t\tRule.AppliesTo.Add(TEXT(\"{Literal(ClassPath)}\"));");
				}
				foreach (string ClassPath in Rule.NotApplicableTo)
				{
					Out.AppendLine($"\t\t\t\tRule.NotApplicableTo.AddDefaulted_GetRef().AssetClass = TEXT(\"{Literal(ClassPath)}\");");
				}
				Out.AppendLine("\t\t\t}");
			}
			Out.AppendLine();
			Out.AppendLine("\t\t\treturn Result;");
			Out.AppendLine("\t\t}");
			Out.AppendLine();
		}
		Out.AppendLine("\t}");
		Out.AppendLine();

		Out.AppendLine("\tTConstArrayView<FCompiledCatalogue> GetCatalogues()");
		Out.AppendLine("\t{");
		Out.AppendLine("\t\tstatic const TArray<FCompiledCatalogue> Compiled = []()");
		Out.AppendLine("\t\t{");
		Out.AppendLine("\t\t\tTArray<FCompiledCatalogue> Result;");
		Out.AppendLine($"\t\t\tResult.Reserve({Catalogues.Count});");
		foreach (Catalogue Entry in Catalogues)
		{
			Out.AppendLine($"\t\t\tResult.Add(Private::MakeCompiledCatalogue(TEXT(\"{Literal(Entry.Name)}\"), Make{Entry.Name}Catalogue()));");
		}
		Out.AppendLine();
		Out.AppendLine("\t\t\treturn Result;");
		Out.AppendLine("\t\t}();");
		Out.AppendLine();
		Out.AppendLine("\t\treturn Compiled;");
		Out.AppendLine("\t}");
		Out.AppendLine("}");

		return Out.ToString();
	}
}
