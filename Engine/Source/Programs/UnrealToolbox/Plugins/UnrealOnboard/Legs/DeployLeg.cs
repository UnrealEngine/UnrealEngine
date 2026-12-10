// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using System.Text.Json.Nodes;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>Runs deploy with accepted input. The executor contains no editable form state.</summary>
[LegType("deploy")]
sealed class DeployLeg : ILeg
{
	internal const string PortKey = "deploy.p4.port";
	internal const string UserKey = "deploy.p4.user";
	internal const string ClientKey = "deploy.p4.client";
	internal const string RootKey = "deploy.p4.root";
	internal const string ToolIdKey = "deploy.tool.id";
	internal const string ToolPinKey = "deploy.tool.pin";
	internal const string WorkspaceReviewKey = "deploy.workspace.review";
	internal const string UnattendedKey = "deploy.unattended";
	const string DeployExecutable = "deploy.exe";

	readonly IP4WorkspaceProvider _workspaceProvider;
	readonly IHordeToolService _toolService;
	readonly IProcessRunner _processRunner;
	readonly UnattendedDeployResources _resources;

	public DeployLeg(IP4WorkspaceProvider workspaceProvider, IHordeToolService toolService, IProcessRunner processRunner, UnattendedDeployResources resources)
	{
		_workspaceProvider = workspaceProvider;
		_toolService = toolService;
		_processRunner = processRunner;
		_resources = resources;
	}

	public async Task<LegResult> ExecuteAsync(JsonNode? config, DirectoryReference journeyDir, TravelPackage package, IFlightPlanContext context, IOutputWriter output, CancellationToken ct)
	{
		BoardingPassParameters parameters = package is BoardingPass pass ? pass.Parameters : BoardingPassParameters.Empty;
		FileReference ticket = JourneyPaths.Ticket(journeyDir);
		List<string> arguments = new List<string>(BuildArguments(context, ticket));
		arguments.AddRange(parameters.BuildArguments(context));
		IReadOnlyList<string> secrets = parameters.GetSecrets(context);
		string? toolId = context.Get<string>(ToolIdKey);
		if (string.IsNullOrWhiteSpace(toolId))
		{
			throw new OnboardRequirementException(new OnboardRequirement(OnboardRequirementKind.Input,
				"The accepted deploy input has no tool identity.", new[] { OnboardInputNames.ToolId }));
		}
		ResolvedTool tool = await _toolService.ResolveAsync(toolId, context.Get<string>(ToolPinKey), ct);
		FileReference deployExe = FileReference.Combine(tool.Directory, DeployExecutable);

		// Parameter values travel as arguments. Preserve the original ticket content.
		await FileReference.WriteAllTextAsync(ticket, package.RawJson, ct);
		await ValidateBeforeLaunchAsync(context, package, ct);
		bool unattended = context.Get<bool>(UnattendedKey);
		string workspaceRoot = context.Get<string>(RootKey)!;
		if (unattended)
		{
			_resources.CheckBeforeLaunch(workspaceRoot, ct);
		}
		ct.ThrowIfCancellationRequested();

		void WriteOutput(OutputLine line) => output.Write(line with { Text = Redact(line.Text, secrets) });
		try
		{
			await using IAwaitableProcessHandle handle = _processRunner.Start(new ContainedLaunch(deployExe.FullName, arguments)
			{
				CloseStandardInput = unattended,
				Output = new SplitOutputBlock(WriteOutput, WriteOutput),
			});
			int exitCode = unattended
				? await _resources.WaitForExitAsync(handle, workspaceRoot, ct)
				: await handle.WaitForExitAsync(ct);
			return exitCode == 0 ? LegResult.Completed : LegResult.Failed;
		}
		catch (OperationCanceledException) when (ct.IsCancellationRequested)
		{
			return LegResult.Cancelled;
		}
		catch (Exception ex) when (secrets.Count > 0)
		{
			throw new InvalidOperationException(Redact(ex.Message, secrets));
		}
	}

	async Task ValidateBeforeLaunchAsync(IReadOnlyFlightPlanContext context, TravelPackage package, CancellationToken ct)
	{
		string? port = context.Get<string>(PortKey);
		string? user = context.Get<string>(UserKey);
		string? client = context.Get<string>(ClientKey);
		string? root = context.Get<string>(RootKey);
		string? targetStream = (package as BoardingPass)?.Stream;
		if (OnboardInputPreparation.ValidateDeployFields(port, user, client, root) is string fieldError)
		{
			throw new OnboardRequirementException(new OnboardRequirement(OnboardRequirementKind.Input, fieldError,
				new[] { OnboardInputNames.Port, OnboardInputNames.User, OnboardInputNames.Client, OnboardInputNames.Root }));
		}
		if (File.Exists(Path.TrimEndingDirectorySeparator(Path.GetFullPath(root!))))
		{
			throw new OnboardRequirementException(new OnboardRequirement(OnboardRequirementKind.Input,
				"Choose a folder, not an existing file.", new[] { OnboardInputNames.Root }));
		}
		P4WorkspaceValidation current = await _workspaceProvider.ValidateWorkspaceForExecutionAsync(port, user, client!, root!, targetStream, ct);
		if (!current.IsValid)
		{
			throw new OnboardRequirementException(new OnboardRequirement(OnboardRequirementKind.Prerequisite,
				current.Message ?? "Resolve opened files before changing the workspace stream.", new[] { OnboardInputNames.Workspace }, "Perforce"));
		}
		OnboardWorkspaceReview? accepted = context.Get<OnboardWorkspaceReview>(WorkspaceReviewKey);
		if (accepted == null || accepted.Port != port || accepted.User != user || accepted.Client != client
			|| !WorkspaceValidation.SamePath(accepted.Root, root) || accepted.TargetStream != targetStream || accepted.Check != current)
		{
			throw new OnboardRequirementException(new OnboardRequirement(OnboardRequirementKind.Review,
				"Workspace details changed after acceptance. Review the current workspace and prepare a new journey.",
				new[] { OnboardInputNames.Workspace }, "Perforce", "Prepare again"));
		}
	}

	static string Redact(string text, IReadOnlyList<string> secrets)
	{
		foreach (string secret in secrets)
		{
			text = text.Replace(secret, "[redacted]", StringComparison.Ordinal);
		}
		return text;
	}

	internal static IReadOnlyList<string> BuildArguments(IReadOnlyFlightPlanContext context, FileReference ticket)
	{
		List<string> args = new List<string> { $"--ticket={ticket.FullName}" };
		Add(args, "root", context.Get<string>(RootKey));
		Add(args, "port", context.Get<string>(PortKey));
		Add(args, "user", context.Get<string>(UserKey));
		Add(args, "client", context.Get<string>(ClientKey));
		return args;

		static void Add(List<string> args, string name, string? value)
		{
			if (!string.IsNullOrWhiteSpace(value))
			{
				args.Add($"--{name}={value}");
			}
		}
	}

	/// <summary>Declared nonblank identity fields independently override their configured defaults.</summary>
	internal static (string ToolId, string? PinnedDeploymentId) ResolveToolIdentity(JsonNode? config, string toolId, string? pin,
		ILogger logger, out bool toolDeclared, out bool pinDeclared)
	{
		DeclaredToolIdentity? declared;
		try
		{
			declared = config.Deserialize<DeclaredToolIdentity>(UnrealOnboardJson.Options);
		}
		catch (JsonException ex)
		{
			logger.LogWarning(ex, "The deploy leg config is not a tool identity. Using the configured deploy tool.");
			declared = null;
		}
		toolDeclared = !string.IsNullOrWhiteSpace(declared?.ToolId);
		pinDeclared = !string.IsNullOrWhiteSpace(declared?.PinnedDeploymentId);
		return (toolDeclared ? declared!.ToolId! : toolId, pinDeclared ? declared!.PinnedDeploymentId : pin);
	}

	sealed record DeclaredToolIdentity(string? ToolId, string? PinnedDeploymentId);
}
