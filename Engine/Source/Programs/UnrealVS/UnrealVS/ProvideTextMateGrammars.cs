// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.Shell;
using System;
using System.IO;

namespace UnrealVS
{
	/// <summary>
	/// Registers a folder of TextMate grammars and themes with Visual Studio's TextMate service, optionally with a
	/// language-configuration.json for a grammar scope. See https://learn.microsoft.com/visualstudio/extensibility/language-configuration
	/// </summary>
	[AttributeUsage(AttributeTargets.Class, AllowMultiple = true, Inherited = true)]
	internal sealed class ProvideTextMateGrammarsAttribute : RegistrationAttribute
	{
		private const string RepositoriesKey = @"TextMate\Repositories";
		private const string GrammarMappingKey = @"TextMate\LanguageConfiguration\GrammarMapping";

		/// <param name="repositoryName">Unique name for this grammar repository.</param>
		/// <param name="grammarsFolder">Folder containing the grammar files, relative to the extension install folder.</param>
		public ProvideTextMateGrammarsAttribute(string repositoryName, string grammarsFolder)
		{
			RepositoryName = repositoryName;
			GrammarsFolder = grammarsFolder;
		}

		public string RepositoryName { get; }
		public string GrammarsFolder { get; }

		/// <summary>Grammar scope name (the grammar's "scopeName", e.g. "source.verse") to attach <see cref="LanguageConfiguration"/> to.</summary>
		public string ScopeName { get; set; }

		/// <summary>language-configuration.json path, relative to the extension install folder.</summary>
		public string LanguageConfiguration { get; set; }

		public override void Register(RegistrationContext context)
		{
			using (Key key = context.CreateKey(RepositoriesKey))
			{
				key.SetValue(RepositoryName, Path.Combine(context.ComponentPath, GrammarsFolder));
			}

			if (!string.IsNullOrEmpty(ScopeName) && !string.IsNullOrEmpty(LanguageConfiguration))
			{
				using (Key key = context.CreateKey(GrammarMappingKey))
				{
					key.SetValue(ScopeName, Path.Combine(context.ComponentPath, LanguageConfiguration));
				}
			}
		}

		public override void Unregister(RegistrationContext context)
		{
			context.RemoveValue(RepositoriesKey, RepositoryName);
			if (!string.IsNullOrEmpty(ScopeName))
			{
				context.RemoveValue(GrammarMappingKey, ScopeName);
			}
		}
	}
}
