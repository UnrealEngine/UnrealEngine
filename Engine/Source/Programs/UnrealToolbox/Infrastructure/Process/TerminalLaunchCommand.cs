// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealToolbox
{
	/// <summary>The argument-only handoff used by the first Windows terminal backend.</summary>
	/// <remarks>
	/// The manifest's "terminal" identifier is platform-neutral. Executable suffix validation here is
	/// Windows backend policy, not a portable executable test. When adding another backend, separate
	/// eligibility and terminal bootstrap from the shared argv/cwd contract and UI capability checks.
	/// </remarks>
	internal sealed record TerminalLaunchCommand(string Executable, string WorkingDirectory, IReadOnlyList<string> Arguments)
	{
		public static TerminalLaunchCommand Parse(IReadOnlyList<string> arguments)
		{
			if (arguments.Count < 5 || arguments[4] != "--")
			{
				throw new ArgumentException("Expected --executable <path> --working-directory <path> -- <arguments>.");
			}
			string? executable = null;
			string? directory = null;
			for (int index = 0; index < 4; index += 2)
			{
				switch (arguments[index])
				{
					case "--executable" when executable == null:
						executable = arguments[index + 1];
						break;
					case "--working-directory" when directory == null:
						directory = arguments[index + 1];
						break;
					default:
						throw new ArgumentException("Unknown or repeated terminal helper option.");
				}
			}
			TerminalLaunchCommand command = new TerminalLaunchCommand(executable ?? String.Empty, directory ?? String.Empty, arguments.Skip(5).ToArray());
			command.Validate();
			return command;
		}

		public void Validate()
		{
			if (String.IsNullOrEmpty(Executable) || Executable.Contains('\0', StringComparison.Ordinal) || !Path.IsPathFullyQualified(Executable))
			{
				throw new ArgumentException("The terminal executable must be a fully qualified path without NUL characters.");
			}
			if (!IsNativeExecutable(Executable))
			{
				throw new ArgumentException("Run in terminal currently supports native .exe and .com executables, not scripts or batch launchers.");
			}
			if (String.IsNullOrEmpty(WorkingDirectory) || WorkingDirectory.Contains('\0', StringComparison.Ordinal) || !Path.IsPathFullyQualified(WorkingDirectory))
			{
				throw new ArgumentException("The terminal working directory must be a fully qualified path without NUL characters.");
			}
			if (Arguments == null || Arguments.Any(argument => argument == null || argument.Contains('\0', StringComparison.Ordinal)))
			{
				throw new ArgumentException("Terminal arguments cannot contain null entries or NUL characters.");
			}
		}

		public static bool IsNativeExecutable(string executable)
			=> String.Equals(Path.GetExtension(executable), ".exe", StringComparison.OrdinalIgnoreCase)
				|| String.Equals(Path.GetExtension(executable), ".com", StringComparison.OrdinalIgnoreCase);

		public IReadOnlyList<string> ToHelperArguments()
		{
			Validate();
			return new[] { "terminal-run", "--executable", Executable, "--working-directory", WorkingDirectory, "--" }.Concat(Arguments).ToArray();
		}
	}
}
