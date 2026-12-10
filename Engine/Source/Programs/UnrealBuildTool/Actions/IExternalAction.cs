// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Immutable;
using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// A line of action output together with its originating stream.
/// </summary>
/// <param name="Text">Output text.</param>
/// <param name="IsError">Whether the line originated from stderr.</param>
readonly record struct ActionOutputLine(string Text, bool IsError);

interface IExternalAction
{
	/// <summary>
	/// The type of this action (for debugging purposes).
	/// </summary>
	ActionType ActionType { get; }

	/// <summary>
	/// Artifact support for this step
	/// </summary>
	ArtifactMode ArtifactMode { get; }

	/// <summary>
	/// Every file this action depends on.  These files need to exist and be up to date in order for this action to even be considered
	/// </summary>
	IEnumerable<FileItem> PrerequisiteItems { get; }

	/// <summary>
	/// The files that this action produces after completing
	/// </summary>
	IEnumerable<FileItem> ProducedItems { get; }

	/// <summary>
	/// Items that should be deleted before running this action
	/// </summary>
	IEnumerable<FileItem> DeleteItems { get; }

	/// <summary>
	/// Root paths for this action (generally engine root project root, toolchain root, sdk root)
	/// </summary>
	CppRootPaths RootPaths { get; }

	/// <summary>
	/// For C++ source files, specifies a dependency list file used to check changes to header files
	/// </summary>
	FileItem? DependencyListFile { get; }

	/// <summary>
	/// Directory from which to execute the program to create produced items
	/// </summary>
	DirectoryReference WorkingDirectory { get; }

	/// <summary>
	/// The command to run to create produced items
	/// </summary>
	FileReference CommandPath { get; }

	/// <summary>
	/// Command-line parameters to pass to the program
	/// </summary>
	string CommandArguments { get; }

	/// <summary>
	/// Any arguments used in a response file to specify arguments to the executable.
	/// The response file is expected to be passed as part of <see cref="CommandArguments"/>.
	/// </summary>
	ImmutableArray<string> ResponseFileContents { get; }

	/// <summary>
	/// Version of the command used for this action. This will be considered a dependency.
	/// </summary>
	string CommandVersion { get; }

	/// <summary>
	/// Optional friendly description of the type of command being performed, for example "Compile" or "Link".  Displayed by some executors.
	/// </summary>
	string CommandDescription { get; }

	/// <summary>
	/// Human-readable description of this action that may be displayed as status while invoking the action.  This is often the name of the file being compiled, or an executable file name being linked.  Displayed by some executors.
	/// </summary>
	string StatusDescription { get; }

	/// <summary>
	/// True if this action is allowed to be run on a remote machine when a distributed build system is being used, such as XGE
	/// </summary>
	bool CanExecuteRemotely { get; }

	/// <summary>
	/// True if this action is allowed to be run on a remote machine with SNDBS. Files with #import directives must be compiled locally. Also requires CanExecuteRemotely = true.
	/// </summary>
	bool CanExecuteRemotelyWithSNDBS { get; }

	/// <summary>
	/// True if this action is allowed to be run on a remote machine with XGE. Files with #import directives must be compiled locally. Also requires CanExecuteRemotely = true.
	/// </summary>
	bool CanExecuteRemotelyWithXGE { get; }

	/// <summary>
	/// True if this action can be executed by Unreal Build Accelerator
	/// </summary>
	bool CanExecuteInUBA { get; }

	/// <summary>
	/// True if this action can be executed on a cross-architecture Unreal Build Accelerator helper. If no cross-architecture toolchain is found this setting has no effect
	/// </summary>
	bool CanExecuteInUBACrossArchitecture { get; }

	/// <summary>
	/// True if Unreal Build Accelerator should store this action's intermediate files (.obj, .pch etc) compressed
	/// </summary>
	bool UBACompressOutputs { get; }

	/// <summary>
	/// True if Unreal Build Accelerator should keep this action's outputs in memory and leave zero-byte placeholders on disk
	/// </summary>
	bool UBANoWriteOutputs { get; }

	/// <summary>
	/// True if this action is using the Clang compiler.  Some build systems may be able to optimize for this case.
	/// </summary>
	bool IsClangCompiler { get; }

	/// <summary>
	/// True if the action executor should delete output files on an error.
	/// May not work for XGE, SN-DBS, and FASTBuild executors.
	/// </summary>
	bool DeleteProducedItemsOnError { get; }

	/// <summary>
	/// True if the action executor should force warning output to fail the action when the exit code would otherwise be zero.
	/// Used if the command to be run does not support a warnings as error flag.
	/// May not work for XGE, SN-DBS, and FASTBuild executors.
	/// </summary>
	bool ForceWarningsAsError { get; }

	/// <summary>
	/// Regular expression that fails the action when an output line matches it and the exit code would otherwise be zero.
	/// Used if the command to be run reports some errors without a failing exit code.
	/// May not work for XGE, SN-DBS, and FASTBuild executors.
	/// </summary>
	string? FailureOutputPattern => null;

	/// <summary>
	/// Whether we should log this action, whether executed locally or remotely.  This is useful for actions that take time
	/// but invoke tools without any console output.
	/// </summary>
	bool ShouldOutputStatusDescription { get; }

	/// <summary>
	/// Whether we should output log of this action, whether executed locally or remotely.  This is useful for actions that spam
	/// logs to console output with non critical data
	/// </summary>
	bool ShouldOutputLog { get; }

	/// <summary>
	/// True if any libraries produced by this action should be considered 'import libraries'
	/// </summary>
	bool ProducesImportLibrary { get; }

	/// <summary>
	/// Whether changes in the command line used to generate these produced items should invalidate the action
	/// </summary>
	bool UseActionHistory { get; }

	/// <summary>
	/// True if this action should be scheduled early. Some actions can take a long time (pch) and need to start very early
	/// If set to true it will propagate high priority to all its prerequisite tasks
	/// </summary>
	bool IsHighPriority { get; }

	/// <summary>
	/// Used to determine how much weight(CPU and Memory work) this action is.
	/// </summary>
	double Weight { get; }

	/// <summary>
	/// Used to determine which cache bucket should be used for this action
	/// Using different cache buckets is an optimization where we want one build to use as few buckets as possible while 
	/// two different builds should not use the same bucket if there is no chance their cache entries will be the same
	/// </summary>
	public ActionCacheBucket CacheBucket { get; }

	/// <summary>
	/// Process an action's output in some way.
	/// </summary>
	/// <param name="output">The output from the action having ran.</param>
	/// <returns>Processed output.</returns>
	IEnumerable<ActionOutputLine> ProcessOutput(IEnumerable<ActionOutputLine> output) => output;
}
