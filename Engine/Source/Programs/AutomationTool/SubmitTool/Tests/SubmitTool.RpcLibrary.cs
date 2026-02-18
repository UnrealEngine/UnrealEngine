// Copyright Epic Games, Inc. All Rights Reserved.

using Gauntlet;
using System;
using System.Collections.Generic;

namespace SubmitTool.Automation
{
	/// <summary>
	/// SubmitTool RPC library (run validators, verify submit tool fields etc)
	/// </summary>
	public class SubmitToolRpcLibrary : BaseRpcLibrary
	{
		const string SET_CHANGELIST_DESCRIPTION_RPC = "SetChangelistDescription";
		const string RUN_VALIDATOR_RPC = "RunValidator";
		const string GET_VALIDATOR_STATE_RPC = "GetValidatorState";
		const string CLOSE_APPLICATION_RPC = "CloseApplication";

		private static readonly Lazy<SubmitToolRpcLibrary> LibraryInstance = new Lazy<SubmitToolRpcLibrary>(() => new SubmitToolRpcLibrary());

		public static SubmitToolRpcLibrary Instance { get { return LibraryInstance.Value; } }

		private SubmitToolRpcLibrary()
		{
		}

		/// <summary>
		/// Run a submit tool validator.
		/// </summary>
		/// <param name="InTarget">Rpc Target to run against</param>
		/// <param name="ValidatorArgs">Arguments containing the name id of the SubmitTool validator as specified in config e.g. "Preflight", "Tag"</param>
		/// <param name="InTimeoutMs">Timeout for RPC expected finish in milliseconds</param>
		public BaseRpcResponse RunValidator(RpcTarget InTarget, Dictionary<string, object> ValidatorArgs, int InTimeoutMs = 0)
		{
			return RunRpc(InTarget, RUN_VALIDATOR_RPC, ValidatorArgs, InTimeoutMs);
		}

		/// <summary>
		/// Query validator state
		/// </summary>
		/// <param name="ValidatorArgs">Arguments containing the name id of the SubmitTool validator as specified in config e.g. "Preflight", "Tag"</param>
		/// <param name="InTimeoutMs">Timeout for RPC expected finish in milliseconds</param>
		public BaseRpcResponse GetValidatorState(RpcTarget InTarget, Dictionary<string, object> ValidatorArgs, int InTimeoutMs = 0)
		{
			return RunRpc(InTarget, GET_VALIDATOR_STATE_RPC, ValidatorArgs, InTimeoutMs);
		}

		/// <summary>
		/// Request close for SubmitTool application.
		/// </summary>
		/// <param name="InTarget">Rpc Target to run against</param>
		/// <param name="InTimeoutMs">Timeout for RPC expected finish in milliseconds</param>
		public BaseRpcResponse CloseApplication(RpcTarget InTarget, int InTimeoutMs = 0)
		{
			return RunRpc(InTarget, CLOSE_APPLICATION_RPC, null, InTimeoutMs);
		}

		/// <summary>
		/// Set the description of the current changelist.
		/// </summary>
		/// <param name="InTarget">Rpc Target to run against</param>
		/// <param name="ChangelistDescriptionArgs">Changelist description to be set for the current CL</param>
		/// <param name="InTimeoutMs">Timeout for RPC expected finish in milliseconds</param>
		public BaseRpcResponse SetChangelistDescription(RpcTarget InTarget, Dictionary<string, object> ChangelistDescriptionArgs, int InTimeoutMs = 0)
		{
			return RunRpc(InTarget, SET_CHANGELIST_DESCRIPTION_RPC, ChangelistDescriptionArgs, InTimeoutMs);
		}
	}
}