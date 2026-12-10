// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using HordeServer.VersionControl.Lore;

namespace HordeServer.Tests
{
	[TestClass]
	public class LoreExceptionTests
	{
		#region LoreServiceException Tests

		[TestMethod]
		public void LoreServiceException_SetsMessage()
		{
			// Arrange
			string message = "Test error message";

			// Act
			LoreServiceException exception = new LoreServiceException(message);

			// Assert
			Assert.AreEqual(message, exception.Message);
		}

		[TestMethod]
		public void LoreServiceException_SetsGrpcStatus_DefaultsToInternal()
		{
			// Arrange & Act
			LoreServiceException exception = new LoreServiceException("Test message");

			// Assert
			Assert.AreEqual(Grpc.Core.StatusCode.Internal, exception.GrpcStatus);
		}

		[TestMethod]
		public void LoreServiceException_SetsGrpcStatus_CustomStatus()
		{
			// Arrange & Act
			LoreServiceException exception = new LoreServiceException("Test message", Grpc.Core.StatusCode.Unavailable);

			// Assert
			Assert.AreEqual(Grpc.Core.StatusCode.Unavailable, exception.GrpcStatus);
		}

		[TestMethod]
		public void LoreServiceException_PreservesInnerException()
		{
			// Arrange
			Exception innerException = new InvalidOperationException("Inner error");

			// Act
			LoreServiceException exception = new LoreServiceException("Outer message", innerException);

			// Assert
			Assert.AreEqual(innerException, exception.InnerException);
			Assert.AreEqual("Outer message", exception.Message);
			Assert.AreEqual(Grpc.Core.StatusCode.Internal, exception.GrpcStatus);
		}

		[TestMethod]
		public void LoreServiceException_PreservesInnerException_WithCustomStatus()
		{
			// Arrange
			Exception innerException = new InvalidOperationException("Inner error");

			// Act
			LoreServiceException exception = new LoreServiceException("Outer message", innerException, Grpc.Core.StatusCode.Unknown);

			// Assert
			Assert.AreEqual(innerException, exception.InnerException);
			Assert.AreEqual("Outer message", exception.Message);
			Assert.AreEqual(Grpc.Core.StatusCode.Unknown, exception.GrpcStatus);
		}

		#endregion

		#region LoreAuthorizationException Tests

		[TestMethod]
		public void LoreAuthorizationException_SetsPermissionDenied()
		{
			// Arrange & Act
			LoreAuthorizationException exception = new LoreAuthorizationException("Access denied");

			// Assert
			Assert.AreEqual(Grpc.Core.StatusCode.PermissionDenied, exception.GrpcStatus);
			Assert.AreEqual("Access denied", exception.Message);
		}

		[TestMethod]
		public void LoreAuthorizationException_InheritsFromLoreServiceException()
		{
			// Arrange & Act
			LoreAuthorizationException exception = new LoreAuthorizationException("Test");

			// Assert
			Assert.IsInstanceOfType(exception, typeof(LoreServiceException));
		}

		#endregion

		#region LoreBranchNotFoundException Tests

		[TestMethod]
		public void LoreBranchNotFoundException_SetsNotFound()
		{
			// Arrange & Act
			LoreBranchNotFoundException exception = new LoreBranchNotFoundException("Branch 'main' not found");

			// Assert
			Assert.AreEqual(Grpc.Core.StatusCode.NotFound, exception.GrpcStatus);
			Assert.AreEqual("Branch 'main' not found", exception.Message);
		}

		[TestMethod]
		public void LoreBranchNotFoundException_InheritsFromLoreServiceException()
		{
			// Arrange & Act
			LoreBranchNotFoundException exception = new LoreBranchNotFoundException("Test");

			// Assert
			Assert.IsInstanceOfType(exception, typeof(LoreServiceException));
		}

		#endregion

		#region LoreRepositoryNotFoundException Tests

		[TestMethod]
		public void LoreRepositoryNotFoundException_SetsNotFound()
		{
			// Arrange & Act
			LoreRepositoryNotFoundException exception = new LoreRepositoryNotFoundException("Repository 'UE5' not found");

			// Assert
			Assert.AreEqual(Grpc.Core.StatusCode.NotFound, exception.GrpcStatus);
			Assert.AreEqual("Repository 'UE5' not found", exception.Message);
		}

		[TestMethod]
		public void LoreRepositoryNotFoundException_InheritsFromLoreServiceException()
		{
			// Arrange & Act
			LoreRepositoryNotFoundException exception = new LoreRepositoryNotFoundException("Test");

			// Assert
			Assert.IsInstanceOfType(exception, typeof(LoreServiceException));
		}

		#endregion

		#region LoreRevisionNotFoundException Tests

		[TestMethod]
		public void LoreRevisionNotFoundException_SetsNotFound()
		{
			// Arrange & Act
			LoreRevisionNotFoundException exception = new LoreRevisionNotFoundException("Revision '12345' not found");

			// Assert
			Assert.AreEqual(Grpc.Core.StatusCode.NotFound, exception.GrpcStatus);
			Assert.AreEqual("Revision '12345' not found", exception.Message);
		}

		[TestMethod]
		public void LoreRevisionNotFoundException_InheritsFromLoreServiceException()
		{
			// Arrange & Act
			LoreRevisionNotFoundException exception = new LoreRevisionNotFoundException("Test");

			// Assert
			Assert.IsInstanceOfType(exception, typeof(LoreServiceException));
		}

		#endregion

		#region LoreBranchExistsException Tests

		[TestMethod]
		public void LoreBranchExistsException_SetsAlreadyExists()
		{
			// Arrange & Act
			LoreBranchExistsException exception = new LoreBranchExistsException("Branch 'feature' already exists");

			// Assert
			Assert.AreEqual(Grpc.Core.StatusCode.AlreadyExists, exception.GrpcStatus);
			Assert.AreEqual("Branch 'feature' already exists", exception.Message);
		}

		[TestMethod]
		public void LoreBranchExistsException_InheritsFromLoreServiceException()
		{
			// Arrange & Act
			LoreBranchExistsException exception = new LoreBranchExistsException("Test");

			// Assert
			Assert.IsInstanceOfType(exception, typeof(LoreServiceException));
		}

		#endregion

		#region LoreBranchProtectedException Tests

		[TestMethod]
		public void LoreBranchProtectedException_SetsFailedPrecondition()
		{
			// Arrange & Act
			LoreBranchProtectedException exception = new LoreBranchProtectedException("Branch 'main' is protected");

			// Assert
			Assert.AreEqual(Grpc.Core.StatusCode.FailedPrecondition, exception.GrpcStatus);
			Assert.AreEqual("Branch 'main' is protected", exception.Message);
		}

		[TestMethod]
		public void LoreBranchProtectedException_InheritsFromLoreServiceException()
		{
			// Arrange & Act
			LoreBranchProtectedException exception = new LoreBranchProtectedException("Test");

			// Assert
			Assert.IsInstanceOfType(exception, typeof(LoreServiceException));
		}

		#endregion

		#region LoreLockConflictException Tests

		[TestMethod]
		public void LoreLockConflictException_SetsAborted()
		{
			// Arrange & Act
			LoreLockConflictException exception = new LoreLockConflictException("File is locked by another user");

			// Assert
			Assert.AreEqual(Grpc.Core.StatusCode.Aborted, exception.GrpcStatus);
			Assert.AreEqual("File is locked by another user", exception.Message);
		}

		[TestMethod]
		public void LoreLockConflictException_InheritsFromLoreServiceException()
		{
			// Arrange & Act
			LoreLockConflictException exception = new LoreLockConflictException("Test");

			// Assert
			Assert.IsInstanceOfType(exception, typeof(LoreServiceException));
		}

		#endregion

		#region Exception Hierarchy Tests

		[TestMethod]
		public void AllExceptions_InheritFromException()
		{
			// Verify the complete exception hierarchy
			Assert.IsInstanceOfType(new LoreServiceException("test"), typeof(Exception));
			Assert.IsInstanceOfType(new LoreAuthorizationException("test"), typeof(Exception));
			Assert.IsInstanceOfType(new LoreBranchNotFoundException("test"), typeof(Exception));
			Assert.IsInstanceOfType(new LoreRepositoryNotFoundException("test"), typeof(Exception));
			Assert.IsInstanceOfType(new LoreRevisionNotFoundException("test"), typeof(Exception));
			Assert.IsInstanceOfType(new LoreBranchExistsException("test"), typeof(Exception));
			Assert.IsInstanceOfType(new LoreBranchProtectedException("test"), typeof(Exception));
			Assert.IsInstanceOfType(new LoreLockConflictException("test"), typeof(Exception));
		}

		[TestMethod]
		public void AllNotFoundExceptions_HaveNotFoundStatus()
		{
			// Arrange & Act
			LoreBranchNotFoundException branchNotFound = new LoreBranchNotFoundException("test");
			LoreRepositoryNotFoundException repositoryNotFound = new LoreRepositoryNotFoundException("test");
			LoreRevisionNotFoundException revisionNotFound = new LoreRevisionNotFoundException("test");

			// Assert - All NotFound exceptions should use NotFound status
			Assert.AreEqual(Grpc.Core.StatusCode.NotFound, branchNotFound.GrpcStatus);
			Assert.AreEqual(Grpc.Core.StatusCode.NotFound, repositoryNotFound.GrpcStatus);
			Assert.AreEqual(Grpc.Core.StatusCode.NotFound, revisionNotFound.GrpcStatus);
		}

		#endregion

		#region Cancellation classification

		[TestMethod]
		public void GrpcCancelledRpcException_CountsAsCancellation()
		{
			// The shape that actually fires. Grpc.Net.Client converts a cancelled CancellationToken into
			// an RpcException with StatusCode.Cancelled, not an OperationCanceledException, so without
			// this arm the commit cache's revision-number deadline escapes as an unhandled 500.
			Grpc.Core.RpcException ex = new Grpc.Core.RpcException(
				new Grpc.Core.Status(Grpc.Core.StatusCode.Cancelled, "Call canceled by the client."));

			Assert.IsTrue(LoreServiceCache.IsCancellation(ex));
		}

		[TestMethod]
		public void OperationCanceledException_CountsAsCancellation()
		{
			Assert.IsTrue(LoreServiceCache.IsCancellation(new OperationCanceledException()));
			Assert.IsTrue(LoreServiceCache.IsCancellation(new TaskCanceledException()));
		}

		[TestMethod]
		public void OtherFailures_AreNotCancellation()
		{
			// A real Lore failure reported as a deadline would send the reader to the wrong place.
			foreach (Grpc.Core.StatusCode code in new[] { Grpc.Core.StatusCode.NotFound, Grpc.Core.StatusCode.Internal, Grpc.Core.StatusCode.PermissionDenied, Grpc.Core.StatusCode.DeadlineExceeded })
			{
				Assert.IsFalse(LoreServiceCache.IsCancellation(new Grpc.Core.RpcException(new Grpc.Core.Status(code, "nope"))), $"{code} is not cancellation");
			}

			Assert.IsFalse(LoreServiceCache.IsCancellation(new InvalidOperationException()));
		}

		#endregion
	}
}
