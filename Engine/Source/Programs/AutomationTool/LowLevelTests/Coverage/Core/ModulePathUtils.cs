// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;

namespace LowLevelTests.Coverage.Core
{
	/// <summary>Infers a module name from a source file path.</summary>
	public static class ModulePathUtils
	{
		// Module name = directory just before /Tests/, /Private/, or /Public/.
		public static string ExtractModuleName(string FilePath)
		{
			string Normalized = FilePath.Replace('\\', '/');

			// IndexOf (not LastIndexOf) + Min() below both pick the outermost marker, so a nested
			// /Private/, /Public/, or /Tests/ inside the module still attributes to the module dir.
			int TestsIndex = Normalized.IndexOf("/Tests/", StringComparison.OrdinalIgnoreCase);
			int PrivateIndex = Normalized.IndexOf("/Private/", StringComparison.OrdinalIgnoreCase);
			int PublicIndex = Normalized.IndexOf("/Public/", StringComparison.OrdinalIgnoreCase);

			int CutIndex = new[] { TestsIndex, PrivateIndex, PublicIndex }.Where(Index => Index >= 0).DefaultIfEmpty(-1).Min();
			if (CutIndex < 0)
			{
				return null;
			}

			string PathBeforeMarker = Normalized.Substring(0, CutIndex);
			int LastSlash = PathBeforeMarker.LastIndexOf('/');
			return LastSlash >= 0 ? PathBeforeMarker.Substring(LastSlash + 1) : null;
		}

		/// <summary>Distinct owning modules of a set of source paths; paths with no module marker are dropped.</summary>
		public static HashSet<string> ExtractModuleNames(IEnumerable<string> FilePaths)
		{
			HashSet<string> Modules = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (string FilePath in FilePaths)
			{
				string Module = ExtractModuleName(FilePath);
				if (Module != null)
				{
					Modules.Add(Module);
				}
			}
			return Modules;
		}
	}
}
