// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Interface for toolchain operations that produce output
	/// </summary>
	interface IActionGraphBuilder
	{
		/// <summary>
		/// Adds an action to this graph
		/// </summary>
		/// <param name="action">Action to add</param>
		void AddAction(IExternalAction action);

		/// <summary>
		/// Creates a response file for use in the action graph
		/// </summary>
		/// <param name="location">Location of the response file</param>
		/// <param name="contents">Contents of the file</param>
		/// <param name="allowAsync">Allows the backend to write the file in a separate task.</param>
		void CreateIntermediateTextFile(FileItem location, string contents, bool allowAsync = true);

		/// <summary>
		/// Creates a response file for use in the action graph, with a newline between each string in ContentLines
		/// </summary>
		/// <param name="location">Location of the response file</param>
		/// <param name="contentLines">Contents of the file</param>
		/// <param name="allowAsync">Allows the backend to write the file in a separate task.</param>
		void CreateIntermediateTextFile(FileItem location, IEnumerable<string> contentLines, bool allowAsync = true);

		/// <summary>
		/// Adds a file which is in the non-unity working set
		/// </summary>
		/// <param name="file">The file to add to the working set</param>
		void AddFileToWorkingSet(FileItem file);

		/// <summary>
		/// Adds a file which is a candidate for being in the non-unity working set
		/// </summary>
		/// <param name="file">The file to add to the working set</param>
		void AddCandidateForWorkingSet(FileItem file);

		/// <summary>
		/// Adds a source directory. These folders are scanned recursively for C++ source files.
		/// </summary>
		/// <param name="sourceDir">Base source directory</param>
		void AddSourceDir(DirectoryItem sourceDir);

		/// <summary>
		/// Adds the given source files as dependencies
		/// </summary>
		/// <param name="sourceDir">Source directory containing files to build</param>
		/// <param name="sourceFiles">Contents of the directory</param>
		void AddSourceFiles(DirectoryItem sourceDir, FileItem[] sourceFiles);

		/// <summary>
		/// Adds the scan for the files a module source hash covers. Adding or removing such a file invalidates the makefile.
		/// </summary>
		/// <param name="moduleDirectories">The module's directories that were scanned</param>
		/// <param name="includeTestFiles">Whether the module's Tests folders were scanned</param>
		/// <param name="directoryToSourceHashFiles">The files found in each directory searched</param>
		void AddSourceHashScan(DirectoryItem[] moduleDirectories, bool includeTestFiles, Dictionary<DirectoryItem, FileItem[]> directoryToSourceHashFiles);

		/// <summary>
		/// Adds a list of known header files
		/// </summary>
		/// <param name="headerFiles">List of header files to track</param>
		void AddHeaderFiles(FileItem[] headerFiles);

		/// <summary>
		/// Sets the output items which belong to a particular module
		/// </summary>
		/// <param name="moduleName">Name of the module</param>
		/// <param name="outputItems">Array of output items for this module</param>
		void SetOutputItemsForModule(string moduleName, FileItem[] outputItems);

		/// <summary>
		/// Adds a diagnostic message
		/// </summary>
		/// <param name="message">Message to display</param>
		void AddDiagnostic(string message);
	}
}
