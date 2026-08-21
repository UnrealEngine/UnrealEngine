// Copyright Epic Games, Inc. All Rights Reserved.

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

	public ImmutableArray<string> ResponseFileContents { get; set; } = ImmutableArray<string>.Empty;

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
	public bool bCanExecuteRemotely { get; set; } = false;

	/// <summary>
	/// True if this action is allowed to be run on a remote machine with SNDBS. Files with #import directives must be compiled locally. Also requires bCanExecuteRemotely = true.
	/// </summary>
	public bool bCanExecuteRemotelyWithSNDBS { get; set; } = true;

	/// <summary>
	/// True if this action is allowed to be run on a remote machine with XGE. Files with #import directives must be compiled locally. Also requires bCanExecuteRemotely = true.
	/// </summary>
	public bool bCanExecuteRemotelyWithXGE { get; set; } = true;

	/// <summary>
	/// True if this action can be executed in uba
	/// </summary>
	public bool bCanExecuteInUBA { get; set; } = true;

	/// <summary>
	/// True if this action can be executed on a cross-architecture Unreal Build Accelerator helper. If no cross-architecture toolchain is found this setting has no effect
	/// </summary>
	public bool bCanExecuteInUBACrossArchitecture { get; set; } = true;

	/// <summary>
	/// True if this action is using the Clang compiler.  Some build systems may be able to optimize for this case.
	/// </summary>
	public bool bIsClangCompiler { get; set; } = false;

	/// <summary>
	/// True if the action executor should delete output files on an error.
	/// May not work for XGE, SN-DBS, and FASTBuild executors.
	/// </summary>
	public bool bDeleteProducedItemsOnError { get; set; } = false;

	/// <summary>
	/// True if the action executor should force warning output to fail the action when the exit code would otherwise be zero.
	/// Used if the command to be run does not support a warnings as error flag.
	/// May not work for XGE, SN-DBS, and FASTBuild executors.
	/// </summary>
	public bool bForceWarningsAsError { get; set; } = false;

	/// <summary>
	/// Whether we should log this action, whether executed locally or remotely.  This is useful for actions that take time
	/// but invoke tools without any console output.
	/// </summary>
	public bool bShouldOutputStatusDescription { get; set; } = true;

	/// <inheritdoc/>
	public bool bShouldOutputLog { get; set; } = true;

	/// <summary>
	/// True if any libraries produced by this action should be considered 'import libraries'
	/// </summary>
	public bool bProducesImportLibrary { get; set; } = false;

	/// <inheritdoc/>
	public bool bUseActionHistory { get; set; } = true;

	/// <inheritdoc/>
	public bool bIsHighPriority { get; set; } = false;

	/// <inheritdoc/>
	public double Weight { get; set; } = 1.0;

	/// <inheritdoc/>
	public ActionCacheBucket CacheBucket { get; set; }

	IEnumerable<FileItem> IExternalAction.PrerequisiteItems => PrerequisiteItems;
	IEnumerable<FileItem> IExternalAction.ProducedItems => ProducedItems;
	IEnumerable<FileItem> IExternalAction.DeleteItems => DeleteItems;
	public Action(ActionType InActionType)
	{
		ActionType = InActionType;

		// link actions are going to run locally on SN-DBS so don't try to distribute them as that generates warnings for missing tool templates
		if (ActionType == ActionType.Link)
		{
			bCanExecuteRemotelyWithSNDBS = false;
		}
	}

	public Action(IExternalAction InOther)
	{
		ActionType = InOther.ActionType;
		ArtifactMode = InOther.ArtifactMode;
		PrerequisiteItems = new(InOther.PrerequisiteItems, FileItem.SortByPath);
		ProducedItems = new(InOther.ProducedItems, FileItem.SortByPath);
		DeleteItems = new(InOther.DeleteItems, FileItem.SortByPath);
		RootPaths = new(InOther.RootPaths);
		DependencyListFile = InOther.DependencyListFile;
		WorkingDirectory = InOther.WorkingDirectory;
		CommandPath = InOther.CommandPath;
		CommandArguments = InOther.CommandArguments;
		ResponseFileContents = InOther.ResponseFileContents;
		CommandVersion = InOther.CommandVersion;
		CommandDescription = InOther.CommandDescription;
		StatusDescription = InOther.StatusDescription;
		bCanExecuteRemotely = InOther.bCanExecuteRemotely;
		bCanExecuteRemotelyWithSNDBS = InOther.bCanExecuteRemotelyWithSNDBS;
		bCanExecuteRemotelyWithXGE = InOther.bCanExecuteRemotelyWithXGE;
		bCanExecuteInUBA = InOther.bCanExecuteInUBA;
		bCanExecuteInUBACrossArchitecture = InOther.bCanExecuteInUBACrossArchitecture;
		bIsClangCompiler = InOther.bIsClangCompiler;
		bDeleteProducedItemsOnError = InOther.bDeleteProducedItemsOnError;
		bForceWarningsAsError = InOther.bForceWarningsAsError;
		bShouldOutputStatusDescription = InOther.bShouldOutputStatusDescription;
		bShouldOutputLog = InOther.bShouldOutputLog;
		bProducesImportLibrary = InOther.bProducesImportLibrary;
		bUseActionHistory = InOther.bUseActionHistory;
		bIsHighPriority = InOther.bIsHighPriority;
		Weight = InOther.Weight;
		CacheBucket = InOther.CacheBucket;
	}

	public Action(BinaryArchiveReader Reader)
	{
		ActionType = (ActionType)Reader.ReadByte();
		ArtifactMode = (ArtifactMode)Reader.ReadByte();
		WorkingDirectory = Reader.ReadDirectoryReferenceNotNull();
		CommandPath = Reader.ReadFileReference();
		CommandArguments = Reader.ReadString()!;
		ResponseFileContents = [.. Reader.ReadList(() => Reader.ReadString()!)!];
		CommandVersion = Reader.ReadString()!;
		CommandDescription = Reader.ReadString()!;
		StatusDescription = Reader.ReadString()!;
		bCanExecuteRemotely = Reader.ReadBool();
		bCanExecuteRemotelyWithSNDBS = Reader.ReadBool();
		bCanExecuteRemotelyWithXGE = Reader.ReadBool();
		bCanExecuteInUBA = Reader.ReadBool();
		bCanExecuteInUBACrossArchitecture = Reader.ReadBool();
		bIsClangCompiler = Reader.ReadBool();
		bDeleteProducedItemsOnError = Reader.ReadBool();
		bForceWarningsAsError = Reader.ReadBool();
		bShouldOutputStatusDescription = Reader.ReadBool();
		bShouldOutputLog = Reader.ReadBool();
		bProducesImportLibrary = Reader.ReadBool();
		PrerequisiteItems = Reader.ReadSortedSet(() => Reader.ReadFileItem(), FileItem.SortByPath)!;
		ProducedItems = Reader.ReadSortedSet(() => Reader.ReadFileItem(), FileItem.SortByPath)!;
		DeleteItems = Reader.ReadSortedSet(() => Reader.ReadFileItem(), FileItem.SortByPath)!;
		RootPaths = new(Reader);
		DependencyListFile = Reader.ReadFileItem();
		bUseActionHistory = Reader.ReadBool();
		bIsHighPriority = Reader.ReadBool();
		Weight = Reader.ReadDouble();
		CacheBucket = new(Reader.ReadUnsignedInt(), Reader.ReadString());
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
	public void Write(BinaryArchiveWriter Writer)
	{
		Writer.WriteByte((byte)ActionType);
		Writer.WriteByte((byte)ArtifactMode);
		Writer.WriteDirectoryReference(WorkingDirectory);
		Writer.WriteFileReference(CommandPath);
		Writer.WriteString(CommandArguments);
		Writer.WriteList(ResponseFileContents, Writer.WriteString);
		Writer.WriteString(CommandVersion);
		Writer.WriteString(CommandDescription);
		Writer.WriteString(StatusDescription);
		Writer.WriteBool(bCanExecuteRemotely);
		Writer.WriteBool(bCanExecuteRemotelyWithSNDBS);
		Writer.WriteBool(bCanExecuteRemotelyWithXGE);
		Writer.WriteBool(bCanExecuteInUBA);
		Writer.WriteBool(bCanExecuteInUBACrossArchitecture);
		Writer.WriteBool(bIsClangCompiler);
		Writer.WriteBool(bDeleteProducedItemsOnError);
		Writer.WriteBool(bForceWarningsAsError);
		Writer.WriteBool(bShouldOutputStatusDescription);
		Writer.WriteBool(bShouldOutputLog);
		Writer.WriteBool(bProducesImportLibrary);
		Writer.WriteSortedSet(PrerequisiteItems, Item => Writer.WriteFileItem(Item));
		Writer.WriteSortedSet(ProducedItems, Item => Writer.WriteFileItem(Item));
		Writer.WriteSortedSet(DeleteItems, Item => Writer.WriteFileItem(Item));
		RootPaths.Write(Writer);
		Writer.WriteFileItem(DependencyListFile);
		Writer.WriteBool(bUseActionHistory);
		Writer.WriteBool(bIsHighPriority);
		Writer.WriteDouble(Weight);
		Writer.WriteUnsignedInt(CacheBucket.Id);
		Writer.WriteString(CacheBucket.Key);
	}

	/// <summary>
	/// Reads an action from a JSON file.
	/// </summary>
	/// <param name="Object">The object to parse</param>
	public static Action ImportJson(JsonObject Object)
	{
		Action Action = new(Object.GetEnumField<ActionType>("Type"));

		if (Object.TryGetEnumField("ArtifactMode", out ArtifactMode ArtifactMode))
		{
			Action.ArtifactMode = ArtifactMode;
		}

		if (Object.TryGetStringField("WorkingDirectory", out string? WorkingDirectory))
		{
			Action.WorkingDirectory = new DirectoryReference(WorkingDirectory);
		}

		if (Object.TryGetStringField("CommandPath", out string? CommandPath))
		{
			Action.CommandPath = new FileReference(CommandPath);
		}

		if (Object.TryGetStringField("CommandArguments", out string? CommandArguments))
		{
			Action.CommandArguments = CommandArguments;
		}

		if (Object.TryGetStringArrayField("ResponseFileContents", out string[]? ResponseFileContents))
		{
			Action.ResponseFileContents = [.. ResponseFileContents];
		}

		if (Object.TryGetStringField("CommandVersion", out string? CommandVersion))
		{
			Action.CommandVersion = CommandVersion;
		}

		if (Object.TryGetStringField("CommandDescription", out string? CommandDescription))
		{
			Action.CommandDescription = CommandDescription;
		}

		if (Object.TryGetStringField("StatusDescription", out string? StatusDescription))
		{
			Action.StatusDescription = StatusDescription;
		}

		if (Object.TryGetBoolField("bCanExecuteRemotely", out bool bCanExecuteRemotely))
		{
			Action.bCanExecuteRemotely = bCanExecuteRemotely;
		}

		if (Object.TryGetBoolField("bCanExecuteRemotelyWithSNDBS", out bool bCanExecuteRemotelyWithSNDBS))
		{
			Action.bCanExecuteRemotelyWithSNDBS = bCanExecuteRemotelyWithSNDBS;
		}

		if (Object.TryGetBoolField("bCanExecuteRemotelyWithXGE", out bool bCanExecuteRemotelyWithXGE))
		{
			Action.bCanExecuteRemotelyWithXGE = bCanExecuteRemotelyWithXGE;
		}

		if (Object.TryGetBoolField("bCanExecuteInUBA", out bool bCanExecuteInUBA))
		{
			Action.bCanExecuteInUBA = bCanExecuteInUBA;
		}

		if (Object.TryGetBoolField("bCanExecuteInUBACrossArchitecture", out bool bCanExecuteInUBACrossArchitecture))
		{
			Action.bCanExecuteInUBACrossArchitecture = bCanExecuteInUBACrossArchitecture;
		}

		if (Object.TryGetBoolField("bIsClangCompiler", out bool bIsClangCompiler))
		{
			Action.bIsClangCompiler = bIsClangCompiler;
		}

		if (Object.TryGetBoolField("bDeleteProducedItemsOnError", out bool bDeleteProducedItemsOnError))
		{
			Action.bDeleteProducedItemsOnError = bDeleteProducedItemsOnError;
		}

		if (Object.TryGetBoolField("bForceWarningsAsError", out bool bForceWarningsAsError))
		{
			Action.bForceWarningsAsError = bForceWarningsAsError;
		}

		if (Object.TryGetBoolField("bShouldOutputStatusDescription", out bool bShouldOutputStatusDescription))
		{
			Action.bShouldOutputStatusDescription = bShouldOutputStatusDescription;
		}

		if (Object.TryGetBoolField("bShouldOutputLog", out bool bShouldOutputLog))
		{
			Action.bShouldOutputLog = bShouldOutputLog;
		}

		if (Object.TryGetBoolField("bProducesImportLibrary", out bool bProducesImportLibrary))
		{
			Action.bProducesImportLibrary = bProducesImportLibrary;
		}

		if (Object.TryGetStringArrayField("PrerequisiteItems", out string[]? PrerequisiteItems))
		{
			Action.PrerequisiteItems.UnionWith(PrerequisiteItems.Select(x => FileItem.GetItemByPath(x)));
		}

		if (Object.TryGetStringArrayField("ProducedItems", out string[]? ProducedItems))
		{
			Action.ProducedItems.UnionWith(ProducedItems.Select(x => FileItem.GetItemByPath(x)));
		}

		if (Object.TryGetStringArrayField("DeleteItems", out string[]? DeleteItems))
		{
			Action.DeleteItems.UnionWith(DeleteItems.Select(x => FileItem.GetItemByPath(x)));
		}

		if (Object.TryGetObjectField("RootPaths", out JsonObject? RootPaths))
		{
			Action.RootPaths.Read(RootPaths);
		}

		if (Object.TryGetStringField("DependencyListFile", out string? DependencyListFile))
		{
			Action.DependencyListFile = FileItem.GetItemByPath(DependencyListFile);
		}

		if (Object.TryGetDoubleField("Weight", out double Weight))
		{
			Action.Weight = Weight;
		}

		if (Object.TryGetUnsignedIntegerField("CacheBucket", out uint CacheBucket))
		{
			Action.CacheBucket = (ActionCacheBucket)CacheBucket;
		}
		if (Object.TryGetStringField("CacheBucketKey", out string? CacheBucketKey))
		{
			Action.CacheBucket = new(Action.CacheBucket.Id, CacheBucketKey);
		}

		return Action;
	}

	public override string ToString()
	{
		string ReturnString = "";
		if (CommandPath != null)
		{
			ReturnString += CommandPath + " - ";
		}
		if (CommandArguments != null)
		{
			ReturnString += CommandArguments;
		}
		return ReturnString;
	}
}
