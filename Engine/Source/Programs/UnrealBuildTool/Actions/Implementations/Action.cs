// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Immutable;
using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// A build action.
/// </summary>
internal class Action : IExternalAction
{
	/// <summary>
	/// The type of this action (for debugging purposes).
	/// </summary>
	public ActionType ActionType { get; set; }

	/// <summary>
	/// Artifact support for this step
	/// </summary>
	public ArtifactMode ArtifactMode { get; set; } = ArtifactMode.None;

	/// <summary>
	/// Every file this action depends on.  These files need to exist and be up to date in order for this action to even be considered
	/// </summary>
	public SortedSet<FileItem> PrerequisiteItems { get; set; } = new(FileItem.SortByPath);

	/// <summary>
	/// The files that this action produces after completing
	/// </summary>
	public SortedSet<FileItem> ProducedItems { get; set; } = new(FileItem.SortByPath);

	/// <summary>
	/// Items that should be deleted before running this action
	/// </summary>
	public SortedSet<FileItem> DeleteItems { get; set; } = new(FileItem.SortByPath);

	/// <summary>
	/// Root paths for this action (generally engine root project root, toolchain root, sdk root)
	/// Order needs to be maintained, so a list is used
	/// </summary>
	public CppRootPaths RootPaths { get; set; } = new();

	/// <summary>
	/// For C++ source files, specifies a dependency list file used to check changes to header files
	/// </summary>
	public FileItem? DependencyListFile { get; set; }

	/// <summary>
	/// Directory from which to execute the program to create produced items
	/// </summary>
	public DirectoryReference WorkingDirectory { get; set; } = null!;

	/// <summary>
	/// The command to run to create produced items
	/// </summary>
	public FileReference CommandPath { get; set; } = null!;

	/// <summary>
	/// Command-line parameters to pass to the program
	/// </summary>
	public string CommandArguments { get; set; } = null!;

	public ImmutableArray<string> ResponseFileContents { get; set; } = [];

	/// <summary>
	/// Version of the command used for this action. This will be considered a dependency.
	/// </summary>
	public string CommandVersion { get; set; } = "0";

	/// <summary>
	/// Optional friendly description of the type of command being performed, for example "Compile" or "Link".  Displayed by some executors.
	/// </summary>
	public string CommandDescription { get; set; } = null!;

	/// <summary>
	/// Human-readable description of this action that may be displayed as status while invoking the action.  This is often the name of the file being compiled, or an executable file name being linked.  Displayed by some executors.
	/// </summary>
	public string StatusDescription { get; set; } = "...";

	/// <summary>
	/// True if this action is allowed to be run on a remote machine when a distributed build system is being used, such as XGE
	/// </summary>
	public bool CanExecuteRemotely { get; set; } = false;

	/// <summary>
	/// True if this action is allowed to be run on a remote machine with SNDBS. Files with #import directives must be compiled locally. Also requires CanExecuteRemotely = true.
	/// </summary>
	public bool CanExecuteRemotelyWithSNDBS { get; set; } = true;

	/// <summary>
	/// True if this action is allowed to be run on a remote machine with XGE. Files with #import directives must be compiled locally. Also requires CanExecuteRemotely = true.
	/// </summary>
	public bool CanExecuteRemotelyWithXGE { get; set; } = true;

	/// <summary>
	/// True if this action can be executed in uba
	/// </summary>
	public bool CanExecuteInUBA { get; set; } = true;

	/// <summary>
	/// True if this action can be executed on a cross-architecture Unreal Build Accelerator helper. If no cross-architecture toolchain is found this setting has no effect
	/// </summary>
	public bool CanExecuteInUBACrossArchitecture { get; set; } = true;

	/// <inheritdoc/>
	public bool UBACompressOutputs { get; set; } = false;

	/// <inheritdoc/>
	public bool UBANoWriteOutputs { get; set; } = false;

	/// <summary>
	/// True if this action is using the Clang compiler.  Some build systems may be able to optimize for this case.
	/// </summary>
	public bool IsClangCompiler { get; set; } = false;

	/// <summary>
	/// True if the action executor should delete output files on an error.
	/// May not work for XGE, SN-DBS, and FASTBuild executors.
	/// </summary>
	public bool DeleteProducedItemsOnError { get; set; } = false;

	/// <summary>
	/// True if the action executor should force warning output to fail the action when the exit code would otherwise be zero.
	/// Used if the command to be run does not support a warnings as error flag.
	/// May not work for XGE, SN-DBS, and FASTBuild executors.
	/// </summary>
	public bool ForceWarningsAsError { get; set; } = false;

	/// <summary>
	/// Regular expression that fails the action when an output line matches it and the exit code would otherwise be zero.
	/// Used if the command to be run reports some errors without a failing exit code.
	/// May not work for XGE, SN-DBS, and FASTBuild executors.
	/// </summary>
	public string? FailureOutputPattern { get; set; }

	/// <summary>
	/// Whether we should log this action, whether executed locally or remotely.  This is useful for actions that take time
	/// but invoke tools without any console output.
	/// </summary>
	public bool ShouldOutputStatusDescription { get; set; } = true;

	/// <inheritdoc/>
	public bool ShouldOutputLog { get; set; } = true;

	/// <summary>
	/// True if any libraries produced by this action should be considered 'import libraries'
	/// </summary>
	public bool ProducesImportLibrary { get; set; } = false;

	/// <inheritdoc/>
	public bool UseActionHistory { get; set; } = true;

	/// <inheritdoc/>
	public bool IsHighPriority { get; set; } = false;

	/// <inheritdoc/>
	public double Weight { get; set; } = 1.0;

	/// <inheritdoc/>
	public ActionCacheBucket CacheBucket { get; set; }

	IEnumerable<FileItem> IExternalAction.PrerequisiteItems => PrerequisiteItems;
	IEnumerable<FileItem> IExternalAction.ProducedItems => ProducedItems;
	IEnumerable<FileItem> IExternalAction.DeleteItems => DeleteItems;
	public Action(ActionType inActionType)
	{
		ActionType = inActionType;

		// link actions are going to run locally on SN-DBS so don't try to distribute them as that generates warnings for missing tool templates
		if (ActionType == ActionType.Link)
		{
			CanExecuteRemotelyWithSNDBS = false;
		}
	}

	public Action(IExternalAction inOther)
	{
		ActionType = inOther.ActionType;
		ArtifactMode = inOther.ArtifactMode;
		PrerequisiteItems = new(inOther.PrerequisiteItems, FileItem.SortByPath);
		ProducedItems = new(inOther.ProducedItems, FileItem.SortByPath);
		DeleteItems = new(inOther.DeleteItems, FileItem.SortByPath);
		RootPaths = new(inOther.RootPaths);
		DependencyListFile = inOther.DependencyListFile;
		WorkingDirectory = inOther.WorkingDirectory;
		CommandPath = inOther.CommandPath;
		CommandArguments = inOther.CommandArguments;
		ResponseFileContents = inOther.ResponseFileContents;
		CommandVersion = inOther.CommandVersion;
		CommandDescription = inOther.CommandDescription;
		StatusDescription = inOther.StatusDescription;
		CanExecuteRemotely = inOther.CanExecuteRemotely;
		CanExecuteRemotelyWithSNDBS = inOther.CanExecuteRemotelyWithSNDBS;
		CanExecuteRemotelyWithXGE = inOther.CanExecuteRemotelyWithXGE;
		CanExecuteInUBA = inOther.CanExecuteInUBA;
		CanExecuteInUBACrossArchitecture = inOther.CanExecuteInUBACrossArchitecture;
		UBACompressOutputs = inOther.UBACompressOutputs;
		UBANoWriteOutputs = inOther.UBANoWriteOutputs;
		IsClangCompiler = inOther.IsClangCompiler;
		DeleteProducedItemsOnError = inOther.DeleteProducedItemsOnError;
		ForceWarningsAsError = inOther.ForceWarningsAsError;
		FailureOutputPattern = inOther.FailureOutputPattern;
		ShouldOutputStatusDescription = inOther.ShouldOutputStatusDescription;
		ShouldOutputLog = inOther.ShouldOutputLog;
		ProducesImportLibrary = inOther.ProducesImportLibrary;
		UseActionHistory = inOther.UseActionHistory;
		IsHighPriority = inOther.IsHighPriority;
		Weight = inOther.Weight;
		CacheBucket = inOther.CacheBucket;
	}

	public Action(BinaryArchiveReader reader)
	{
		ActionType = (ActionType)reader.ReadByte();
		ArtifactMode = (ArtifactMode)reader.ReadByte();
		WorkingDirectory = reader.ReadDirectoryReferenceNotNull();
		CommandPath = reader.ReadFileReference();
		CommandArguments = reader.ReadString()!;
		ResponseFileContents = [.. reader.ReadList(() => reader.ReadString()!)!];
		CommandVersion = reader.ReadString()!;
		CommandDescription = reader.ReadString()!;
		StatusDescription = reader.ReadString()!;
		CanExecuteRemotely = reader.ReadBool();
		CanExecuteRemotelyWithSNDBS = reader.ReadBool();
		CanExecuteRemotelyWithXGE = reader.ReadBool();
		CanExecuteInUBA = reader.ReadBool();
		CanExecuteInUBACrossArchitecture = reader.ReadBool();
		IsClangCompiler = reader.ReadBool();
		DeleteProducedItemsOnError = reader.ReadBool();
		ForceWarningsAsError = reader.ReadBool();
		FailureOutputPattern = reader.ReadString();
		ShouldOutputStatusDescription = reader.ReadBool();
		ShouldOutputLog = reader.ReadBool();
		ProducesImportLibrary = reader.ReadBool();
		PrerequisiteItems = reader.ReadSortedSet(() => reader.ReadFileItem(), FileItem.SortByPath)!;
		ProducedItems = reader.ReadSortedSet(() => reader.ReadFileItem(), FileItem.SortByPath)!;
		DeleteItems = reader.ReadSortedSet(() => reader.ReadFileItem(), FileItem.SortByPath)!;
		RootPaths = new(reader);
		DependencyListFile = reader.ReadFileItem();
		UseActionHistory = reader.ReadBool();
		IsHighPriority = reader.ReadBool();
		Weight = reader.ReadDouble();
		CacheBucket = new(reader.ReadUnsignedInt(), reader.ReadString());
		UBACompressOutputs = reader.ReadBool();
		UBANoWriteOutputs = reader.ReadBool();
	}

	internal static IEnumerable<ActionOutputLine> GenericProcessOutput(IEnumerable<ActionOutputLine> output, ActionType actionType)
	{
		foreach (ActionOutputLine line in output)
		{
			// Remove low-value spam lines.
			// Make sure to document which actions any of these lines actually come from!

			// "   Creating library " -> MSVC Link actions, confirmed with MSVC 14.44 and 14.50.
			if (actionType == ActionType.Link && line.Text.StartsWith("   Creating library ", StringComparison.Ordinal))
			{
				continue;
			}

			yield return line;
		}
	}

	public IEnumerable<ActionOutputLine> ProcessOutput(IEnumerable<ActionOutputLine> output) => GenericProcessOutput(output, ActionType);

	/// <summary>
	/// ISerializable: Called when serialized to report additional properties that should be saved
	/// </summary>
	public void Write(BinaryArchiveWriter writer)
	{
		writer.WriteByte((byte)ActionType);
		writer.WriteByte((byte)ArtifactMode);
		writer.WriteDirectoryReference(WorkingDirectory);
		writer.WriteFileReference(CommandPath);
		writer.WriteString(CommandArguments);
		writer.WriteList(ResponseFileContents, writer.WriteString);
		writer.WriteString(CommandVersion);
		writer.WriteString(CommandDescription);
		writer.WriteString(StatusDescription);
		writer.WriteBool(CanExecuteRemotely);
		writer.WriteBool(CanExecuteRemotelyWithSNDBS);
		writer.WriteBool(CanExecuteRemotelyWithXGE);
		writer.WriteBool(CanExecuteInUBA);
		writer.WriteBool(CanExecuteInUBACrossArchitecture);
		writer.WriteBool(IsClangCompiler);
		writer.WriteBool(DeleteProducedItemsOnError);
		writer.WriteBool(ForceWarningsAsError);
		writer.WriteString(FailureOutputPattern);
		writer.WriteBool(ShouldOutputStatusDescription);
		writer.WriteBool(ShouldOutputLog);
		writer.WriteBool(ProducesImportLibrary);
		writer.WriteSortedSet(PrerequisiteItems, item => writer.WriteFileItem(item));
		writer.WriteSortedSet(ProducedItems, item => writer.WriteFileItem(item));
		writer.WriteSortedSet(DeleteItems, item => writer.WriteFileItem(item));
		RootPaths.Write(writer);
		writer.WriteFileItem(DependencyListFile);
		writer.WriteBool(UseActionHistory);
		writer.WriteBool(IsHighPriority);
		writer.WriteDouble(Weight);
		writer.WriteUnsignedInt(CacheBucket.Id);
		writer.WriteString(CacheBucket.Key);
		writer.WriteBool(UBACompressOutputs);
		writer.WriteBool(UBANoWriteOutputs);
	}

	/// <summary>
	/// Reads an action from a JSON file.
	/// </summary>
	/// <param name="jsonObject">The object to parse</param>
	public static Action ImportJson(JsonObject jsonObject)
	{
		Action action = new(jsonObject.GetEnumField<ActionType>("Type"));

		if (jsonObject.TryGetEnumField("ArtifactMode", out ArtifactMode artifactMode))
		{
			action.ArtifactMode = artifactMode;
		}

		if (jsonObject.TryGetStringField("WorkingDirectory", out string? workingDirectory))
		{
			action.WorkingDirectory = new DirectoryReference(workingDirectory);
		}

		if (jsonObject.TryGetStringField("CommandPath", out string? commandPath))
		{
			action.CommandPath = new FileReference(commandPath);
		}

		if (jsonObject.TryGetStringField("CommandArguments", out string? commandArguments))
		{
			action.CommandArguments = commandArguments;
		}

		if (jsonObject.TryGetStringArrayField("ResponseFileContents", out string[]? responseFileContents))
		{
			action.ResponseFileContents = [.. responseFileContents];
		}

		if (jsonObject.TryGetStringField("CommandVersion", out string? commandVersion))
		{
			action.CommandVersion = commandVersion;
		}

		if (jsonObject.TryGetStringField("CommandDescription", out string? commandDescription))
		{
			action.CommandDescription = commandDescription;
		}

		if (jsonObject.TryGetStringField("StatusDescription", out string? statusDescription))
		{
			action.StatusDescription = statusDescription;
		}

		if (jsonObject.TryGetBoolField("bCanExecuteRemotely", out bool canExecuteRemotely))
		{
			action.CanExecuteRemotely = canExecuteRemotely;
		}

		if (jsonObject.TryGetBoolField("bCanExecuteRemotelyWithSNDBS", out bool canExecuteRemotelyWithSNDBS))
		{
			action.CanExecuteRemotelyWithSNDBS = canExecuteRemotelyWithSNDBS;
		}

		if (jsonObject.TryGetBoolField("bCanExecuteRemotelyWithXGE", out bool canExecuteRemotelyWithXGE))
		{
			action.CanExecuteRemotelyWithXGE = canExecuteRemotelyWithXGE;
		}

		if (jsonObject.TryGetBoolField("bCanExecuteInUBA", out bool canExecuteInUBA))
		{
			action.CanExecuteInUBA = canExecuteInUBA;
		}

		if (jsonObject.TryGetBoolField("bCanExecuteInUBACrossArchitecture", out bool canExecuteInUBACrossArchitecture))
		{
			action.CanExecuteInUBACrossArchitecture = canExecuteInUBACrossArchitecture;
		}

		if (jsonObject.TryGetBoolField("bUBACompressOutputs", out bool ubaCompressOutputs))
		{
			action.UBACompressOutputs = ubaCompressOutputs;
		}

		if (jsonObject.TryGetBoolField("bUBANoWriteOutputs", out bool ubaNoWriteOutputs))
		{
			action.UBANoWriteOutputs = ubaNoWriteOutputs;
		}

		if (jsonObject.TryGetBoolField("bIsClangCompiler", out bool isClangCompiler))
		{
			action.IsClangCompiler = isClangCompiler;
		}

		if (jsonObject.TryGetBoolField("bDeleteProducedItemsOnError", out bool deleteProducedItemsOnError))
		{
			action.DeleteProducedItemsOnError = deleteProducedItemsOnError;
		}

		if (jsonObject.TryGetBoolField("bForceWarningsAsError", out bool forceWarningsAsError))
		{
			action.ForceWarningsAsError = forceWarningsAsError;
		}

		if (jsonObject.TryGetStringField("FailureOutputPattern", out string? failureOutputPattern))
		{
			action.FailureOutputPattern = failureOutputPattern;
		}

		if (jsonObject.TryGetBoolField("bShouldOutputStatusDescription", out bool shouldOutputStatusDescription))
		{
			action.ShouldOutputStatusDescription = shouldOutputStatusDescription;
		}

		if (jsonObject.TryGetBoolField("bShouldOutputLog", out bool shouldOutputLog))
		{
			action.ShouldOutputLog = shouldOutputLog;
		}

		if (jsonObject.TryGetBoolField("bProducesImportLibrary", out bool producesImportLibrary))
		{
			action.ProducesImportLibrary = producesImportLibrary;
		}

		if (jsonObject.TryGetStringArrayField("PrerequisiteItems", out string[]? prerequisiteItems))
		{
			action.PrerequisiteItems.UnionWith(prerequisiteItems.Select(x => FileItem.GetItemByPath(x)));
		}

		if (jsonObject.TryGetStringArrayField("ProducedItems", out string[]? producedItems))
		{
			action.ProducedItems.UnionWith(producedItems.Select(x => FileItem.GetItemByPath(x)));
		}

		if (jsonObject.TryGetStringArrayField("DeleteItems", out string[]? deleteItems))
		{
			action.DeleteItems.UnionWith(deleteItems.Select(x => FileItem.GetItemByPath(x)));
		}

		if (jsonObject.TryGetObjectField("RootPaths", out JsonObject? rootPaths))
		{
			action.RootPaths.Read(rootPaths);
		}

		if (jsonObject.TryGetStringField("DependencyListFile", out string? dependencyListFile))
		{
			action.DependencyListFile = FileItem.GetItemByPath(dependencyListFile);
		}

		if (jsonObject.TryGetDoubleField("Weight", out double weight))
		{
			action.Weight = weight;
		}

		if (jsonObject.TryGetUnsignedIntegerField("CacheBucket", out uint cacheBucket))
		{
			action.CacheBucket = (ActionCacheBucket)cacheBucket;
		}
		if (jsonObject.TryGetStringField("CacheBucketKey", out string? cacheBucketKey))
		{
			action.CacheBucket = new(action.CacheBucket.Id, cacheBucketKey);
		}

		return action;
	}

	public override string ToString()
	{
		string returnString = "";
		if (CommandPath != null)
		{
			returnString += CommandPath + " - ";
		}
		if (CommandArguments != null)
		{
			returnString += CommandArguments;
		}
		return returnString;
	}
}
