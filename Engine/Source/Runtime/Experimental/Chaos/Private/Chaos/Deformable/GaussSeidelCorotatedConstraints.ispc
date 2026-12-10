// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

//#####################################################################
// Copyright (c) 2010-2011, Eftychios Sifakis.
//
// Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:
//   * Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
//   * Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer in the documentation and/or
//     other materials provided with the distribution.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING,
// BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT
// SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
// DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
// NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
//#####################################################################

// The 3x3 SVD (SVD3x3 and its two kernels) is a line-by-line ISPC port of the scalar path of "Singular_Value_Decomposition" v1.2
// (McAdams, Selle, Tamstorf, Teran, Sifakis 2011, "Computing the Singular Value Decomposition of 3x3 matrices with minimal branching
// and elementary floating point operations", UW-Madison TR1690), configured as COMPUTE_V_AS_MATRIX + COMPUTE_U_AS_MATRIX.
// Bit-mask selects became select(); the operation order is unchanged, so results match the scalar reference up to the rsqrt approximation.

// Define to refine the Jacobi rsqrt with one Newton step, as in the original (off by default there too)
// #define USE_ACCURATE_RSQRT_IN_JACOBI_CONJUGATION
// #define PERFORM_STRICT_QUATERNION_RENORMALIZATION

// The original runs 4 Jacobi sweeps, which leaves rotation errors up to 2.5e-3 at 10x stretch and 1.6e-2 on some random matrices;
// 5 sweeps bring every tested case below 4e-6 for 13% more time (oracle harness, 520 matrices). Define 4 to match the original bit for bit.
#ifndef GS_COROTATED_SVD_NUM_JACOBI_SWEEPS
#define GS_COROTATED_SVD_NUM_JACOBI_SWEEPS 5
#endif

static const uniform float Four_Gamma_Squared = 5.828427124746190f;	// sqrt(8) + 3
static const uniform float Sine_Pi_Over_Eight = 0.3826834323650898f;	// .5 * sqrt(2 - sqrt(2))
static const uniform float Cosine_Pi_Over_Eight = 0.9238795325112867f;	// .5 * sqrt(2 + sqrt(2))
static const uniform float Sone_half = 0.5f;
static const uniform float Sone = 1.f;
static const uniform float Stiny_number = 1.e-20f;
static const uniform float Ssmall_number = 1.e-12f;

// The reference uses the approximate hardware rsqrt (_mm_rsqrt_ss)
static inline float SVDRsqrt(const float X)
{
	return rsqrt_fast(X);
}

// Singular_Value_Decomposition_Jacobi_Conjugation_Kernel.hpp. The SS*/SQVV* arguments are the permuted aliases of the original macros;
// STMP1..3 of the original equal Ssh * SQVVX/Y/Z under every permutation, so they are formed from the permuted arguments directly.
static inline void JacobiConjugation(float& SS11, float& SS21, float& SS31, float& SS22, float& SS32, float& SS33,
	float& Sqvs, float& SQVVX, float& SQVVY, float& SQVVZ)
{
	float Ssh, Sch, Sc, Ss, Stmp1, Stmp2, Stmp3, Stmp4, Stmp5;

	Ssh = SS21 * Sone_half;
	Stmp5 = SS11 - SS22;

	Stmp2 = Ssh * Ssh;
	const bool bMask1 = Stmp2 >= Stiny_number;
	Ssh = select(bMask1, Ssh, 0.f);
	Sch = select(bMask1, Stmp5, Sone);

	Stmp1 = Ssh * Ssh;
	Stmp2 = Sch * Sch;
	Stmp3 = Stmp1 + Stmp2;
	Stmp4 = SVDRsqrt(Stmp3);

#ifdef USE_ACCURATE_RSQRT_IN_JACOBI_CONJUGATION
	Ss = Stmp4 * Sone_half;
	Sc = Stmp4 * Ss;
	Sc = Stmp4 * Sc;
	Sc = Stmp3 * Sc;
	Stmp4 = Stmp4 + Ss;
	Stmp4 = Stmp4 - Sc;
#endif

	Ssh = Stmp4 * Ssh;
	Sch = Stmp4 * Sch;

	Stmp1 = Four_Gamma_Squared * Stmp1;
	const bool bMask2 = Stmp2 <= Stmp1;

	Ssh = select(bMask2, Sine_Pi_Over_Eight, Ssh);
	Sch = select(bMask2, Cosine_Pi_Over_Eight, Sch);

	Stmp1 = Ssh * Ssh;
	Stmp2 = Sch * Sch;
	Sc = Stmp2 - Stmp1;
	Ss = Sch * Ssh;
	Ss = Ss + Ss;

	// Perform the actual Givens conjugation
#ifndef USE_ACCURATE_RSQRT_IN_JACOBI_CONJUGATION
	Stmp3 = Stmp1 + Stmp2;
	SS33 = SS33 * Stmp3;
	SS31 = SS31 * Stmp3;
	SS32 = SS32 * Stmp3;
	SS33 = SS33 * Stmp3;
#endif

	Stmp1 = Ss * SS31;
	Stmp2 = Ss * SS32;
	SS31 = Sc * SS31;
	SS32 = Sc * SS32;
	SS31 = Stmp2 + SS31;
	SS32 = SS32 - Stmp1;

	Stmp2 = Ss * Ss;
	Stmp1 = SS22 * Stmp2;
	Stmp3 = SS11 * Stmp2;
	Stmp4 = Sc * Sc;
	SS11 = SS11 * Stmp4;
	SS22 = SS22 * Stmp4;
	SS11 = SS11 + Stmp1;
	SS22 = SS22 + Stmp3;
	Stmp4 = Stmp4 - Stmp2;
	Stmp2 = SS21 + SS21;
	SS21 = SS21 * Stmp4;
	Stmp4 = Sc * Ss;
	Stmp2 = Stmp2 * Stmp4;
	Stmp5 = Stmp5 * Stmp4;
	SS11 = SS11 + Stmp2;
	SS21 = SS21 - Stmp5;
	SS22 = SS22 - Stmp2;

	// Compute the cumulative rotation, in quaternion form
	const float STMP1 = Ssh * SQVVX;
	const float STMP2 = Ssh * SQVVY;
	const float STMP3 = Ssh * SQVVZ;
	Ssh = Ssh * Sqvs;

	Sqvs = Sch * Sqvs;
	SQVVX = Sch * SQVVX;
	SQVVY = Sch * SQVVY;
	SQVVZ = Sch * SQVVZ;

	SQVVZ = SQVVZ + Ssh;
	Sqvs = Sqvs - STMP3;
	SQVVX = SQVVX + STMP2;
	SQVVY = SQVVY - STMP1;
}

// Singular_Value_Decomposition_Givens_QR_Factorization_Kernel.hpp (COMPUTE_U_AS_MATRIX). Rotates rows (SA1*, SA2*) to zero SANPIVOT,
// and columns (SU*1, SU*2) of U. Returns the half-angle through Sch/Ssh as the original does.
static inline void GivensQRFactorization(const float SAPIVOT, const float SANPIVOT,
	float& SA11, float& SA21, float& SA12, float& SA22, float& SA13, float& SA23,
	float& SU11, float& SU12, float& SU21, float& SU22, float& SU31, float& SU32)
{
	float Ssh, Sch, Sc, Ss, Stmp1, Stmp2, Stmp3, Stmp4, Stmp5;

	Ssh = SANPIVOT * SANPIVOT;
	const bool bShMask = Ssh >= Ssmall_number;
	Ssh = select(bShMask, SANPIVOT, 0.f);

	Stmp5 = 0.f;
	Sch = Stmp5 - SAPIVOT;
	Sch = max(Sch, SAPIVOT);
	Sch = max(Sch, Ssmall_number);
	const bool bPivotMask = SAPIVOT >= Stmp5;

	Stmp1 = Sch * Sch;
	Stmp2 = Ssh * Ssh;
	Stmp2 = Stmp1 + Stmp2;
	Stmp1 = SVDRsqrt(Stmp2);

	Stmp4 = Stmp1 * Sone_half;
	Stmp3 = Stmp1 * Stmp4;
	Stmp3 = Stmp1 * Stmp3;
	Stmp3 = Stmp2 * Stmp3;
	Stmp1 = Stmp1 + Stmp4;
	Stmp1 = Stmp1 - Stmp3;
	Stmp1 = Stmp1 * Stmp2;

	Sch = Sch + Stmp1;

	const float SchBeforeSwap = Sch;
	Sch = select(bPivotMask, Sch, Ssh);
	Ssh = select(bPivotMask, Ssh, SchBeforeSwap);

	Stmp1 = Sch * Sch;
	Stmp2 = Ssh * Ssh;
	Stmp2 = Stmp1 + Stmp2;
	Stmp1 = SVDRsqrt(Stmp2);

	Stmp4 = Stmp1 * Sone_half;
	Stmp3 = Stmp1 * Stmp4;
	Stmp3 = Stmp1 * Stmp3;
	Stmp3 = Stmp2 * Stmp3;
	Stmp1 = Stmp1 + Stmp4;
	Stmp1 = Stmp1 - Stmp3;

	Sch = Sch * Stmp1;
	Ssh = Ssh * Stmp1;

	Sc = Sch * Sch;
	Ss = Ssh * Ssh;
	Sc = Sc - Ss;
	Ss = Ssh * Sch;
	Ss = Ss + Ss;

	// Rotate matrix A
	Stmp1 = Ss * SA11;
	Stmp2 = Ss * SA21;
	SA11 = Sc * SA11;
	SA21 = Sc * SA21;
	SA11 = SA11 + Stmp2;
	SA21 = SA21 - Stmp1;

	Stmp1 = Ss * SA12;
	Stmp2 = Ss * SA22;
	SA12 = Sc * SA12;
	SA22 = Sc * SA22;
	SA12 = SA12 + Stmp2;
	SA22 = SA22 - Stmp1;

	Stmp1 = Ss * SA13;
	Stmp2 = Ss * SA23;
	SA13 = Sc * SA13;
	SA23 = Sc * SA23;
	SA13 = SA13 + Stmp2;
	SA23 = SA23 - Stmp1;

	// Update matrix U
	Stmp1 = Ss * SU11;
	Stmp2 = Ss * SU12;
	SU11 = Sc * SU11;
	SU12 = Sc * SU12;
	SU11 = SU11 + Stmp2;
	SU12 = SU12 - Stmp1;

	Stmp1 = Ss * SU21;
	Stmp2 = Ss * SU22;
	SU21 = Sc * SU21;
	SU22 = Sc * SU22;
	SU21 = SU21 + Stmp2;
	SU22 = SU22 - Stmp1;

	Stmp1 = Ss * SU31;
	Stmp2 = Ss * SU32;
	SU31 = Sc * SU31;
	SU32 = Sc * SU32;
	SU31 = SU31 + Stmp2;
	SU32 = SU32 - Stmp1;
}

// Conditional swap of two values, the select() form of the original's XOR-mask swap
static inline void MaskedSwap(const bool bMask, float& X, float& Y)
{
	const float OldX = X;
	X = select(bMask, Y, X);
	Y = select(bMask, OldX, Y);
}

// Singular_Value_Decomposition_Main_Kernel_Body.hpp. A = U diag(Sigma) V^T with det U = det V = 1, Sigma sorted by decreasing magnitude
// and only Sigma[2] possibly negative. All matrices are row-major: M[3 * Row + Col].
static inline void SVD3x3(const float A[9], float U[9], float Sigma[3], float V[9])
{
	float Sa11 = A[0], Sa12 = A[1], Sa13 = A[2];
	float Sa21 = A[3], Sa22 = A[4], Sa23 = A[5];
	float Sa31 = A[6], Sa32 = A[7], Sa33 = A[8];
	float Sv11, Sv21, Sv31, Sv12, Sv22, Sv32, Sv13, Sv23, Sv33;
	float Su11, Su21, Su31, Su12, Su22, Su32, Su13, Su23, Su33;
	float Stmp1, Stmp2, Stmp3, Stmp4, Stmp5;

	float Sqvs = 1.f;
	float Sqvvx = 0.f;
	float Sqvvy = 0.f;
	float Sqvvz = 0.f;

	// Compute normal equations matrix
	float Ss11, Ss21, Ss31, Ss22, Ss32, Ss33;
	Ss11 = Sa11 * Sa11;
	Stmp1 = Sa21 * Sa21;
	Ss11 = Stmp1 + Ss11;
	Stmp1 = Sa31 * Sa31;
	Ss11 = Stmp1 + Ss11;

	Ss21 = Sa12 * Sa11;
	Stmp1 = Sa22 * Sa21;
	Ss21 = Stmp1 + Ss21;
	Stmp1 = Sa32 * Sa31;
	Ss21 = Stmp1 + Ss21;

	Ss31 = Sa13 * Sa11;
	Stmp1 = Sa23 * Sa21;
	Ss31 = Stmp1 + Ss31;
	Stmp1 = Sa33 * Sa31;
	Ss31 = Stmp1 + Ss31;

	Ss22 = Sa12 * Sa12;
	Stmp1 = Sa22 * Sa22;
	Ss22 = Stmp1 + Ss22;
	Stmp1 = Sa32 * Sa32;
	Ss22 = Stmp1 + Ss22;

	Ss32 = Sa13 * Sa12;
	Stmp1 = Sa23 * Sa22;
	Ss32 = Stmp1 + Ss32;
	Stmp1 = Sa33 * Sa32;
	Ss32 = Stmp1 + Ss32;

	Ss33 = Sa13 * Sa13;
	Stmp1 = Sa23 * Sa23;
	Ss33 = Stmp1 + Ss33;
	Stmp1 = Sa33 * Sa33;
	Ss33 = Stmp1 + Ss33;

	// Solve symmetric eigenproblem using Jacobi iteration
	for (uniform int Sweep = 1; Sweep <= GS_COROTATED_SVD_NUM_JACOBI_SWEEPS; Sweep++)
	{
		JacobiConjugation(Ss11, Ss21, Ss31, Ss22, Ss32, Ss33, Sqvs, Sqvvx, Sqvvy, Sqvvz);
		JacobiConjugation(Ss22, Ss32, Ss21, Ss33, Ss31, Ss11, Sqvs, Sqvvy, Sqvvz, Sqvvx);
		JacobiConjugation(Ss33, Ss31, Ss32, Ss11, Ss21, Ss22, Sqvs, Sqvvz, Sqvvx, Sqvvy);
	}

	// Normalize quaternion for matrix V
#if !defined(USE_ACCURATE_RSQRT_IN_JACOBI_CONJUGATION) || defined(PERFORM_STRICT_QUATERNION_RENORMALIZATION)
	Stmp2 = Sqvs * Sqvs;
	Stmp1 = Sqvvx * Sqvvx;
	Stmp2 = Stmp1 + Stmp2;
	Stmp1 = Sqvvy * Sqvvy;
	Stmp2 = Stmp1 + Stmp2;
	Stmp1 = Sqvvz * Sqvvz;
	Stmp2 = Stmp1 + Stmp2;

	Stmp1 = SVDRsqrt(Stmp2);
	Stmp4 = Stmp1 * Sone_half;
	Stmp3 = Stmp1 * Stmp4;
	Stmp3 = Stmp1 * Stmp3;
	Stmp3 = Stmp2 * Stmp3;
	Stmp1 = Stmp1 + Stmp4;
	Stmp1 = Stmp1 - Stmp3;

	Sqvs = Sqvs * Stmp1;
	Sqvvx = Sqvvx * Stmp1;
	Sqvvy = Sqvvy * Stmp1;
	Sqvvz = Sqvvz * Stmp1;
#endif

	// Transform quaternion to matrix V
	Stmp1 = Sqvvx * Sqvvx;
	Stmp2 = Sqvvy * Sqvvy;
	Stmp3 = Sqvvz * Sqvvz;
	Sv11 = Sqvs * Sqvs;
	Sv22 = Sv11 - Stmp1;
	Sv33 = Sv22 - Stmp2;
	Sv33 = Sv33 + Stmp3;
	Sv22 = Sv22 + Stmp2;
	Sv22 = Sv22 - Stmp3;
	Sv11 = Sv11 + Stmp1;
	Sv11 = Sv11 - Stmp2;
	Sv11 = Sv11 - Stmp3;
	Stmp1 = Sqvvx + Sqvvx;
	Stmp2 = Sqvvy + Sqvvy;
	Stmp3 = Sqvvz + Sqvvz;
	Sv32 = Sqvs * Stmp1;
	Sv13 = Sqvs * Stmp2;
	Sv21 = Sqvs * Stmp3;
	Stmp1 = Sqvvy * Stmp1;
	Stmp2 = Sqvvz * Stmp2;
	Stmp3 = Sqvvx * Stmp3;
	Sv12 = Stmp1 - Sv21;
	Sv23 = Stmp2 - Sv32;
	Sv31 = Stmp3 - Sv13;
	Sv21 = Stmp1 + Sv21;
	Sv32 = Stmp2 + Sv32;
	Sv13 = Stmp3 + Sv13;

	// Multiply (from the right) with V
	Stmp2 = Sa12;
	Stmp3 = Sa13;
	Sa12 = Sv12 * Sa11;
	Sa13 = Sv13 * Sa11;
	Sa11 = Sv11 * Sa11;
	Stmp1 = Sv21 * Stmp2;
	Sa11 = Sa11 + Stmp1;
	Stmp1 = Sv31 * Stmp3;
	Sa11 = Sa11 + Stmp1;
	Stmp1 = Sv22 * Stmp2;
	Sa12 = Sa12 + Stmp1;
	Stmp1 = Sv32 * Stmp3;
	Sa12 = Sa12 + Stmp1;
	Stmp1 = Sv23 * Stmp2;
	Sa13 = Sa13 + Stmp1;
	Stmp1 = Sv33 * Stmp3;
	Sa13 = Sa13 + Stmp1;

	Stmp2 = Sa22;
	Stmp3 = Sa23;
	Sa22 = Sv12 * Sa21;
	Sa23 = Sv13 * Sa21;
	Sa21 = Sv11 * Sa21;
	Stmp1 = Sv21 * Stmp2;
	Sa21 = Sa21 + Stmp1;
	Stmp1 = Sv31 * Stmp3;
	Sa21 = Sa21 + Stmp1;
	Stmp1 = Sv22 * Stmp2;
	Sa22 = Sa22 + Stmp1;
	Stmp1 = Sv32 * Stmp3;
	Sa22 = Sa22 + Stmp1;
	Stmp1 = Sv23 * Stmp2;
	Sa23 = Sa23 + Stmp1;
	Stmp1 = Sv33 * Stmp3;
	Sa23 = Sa23 + Stmp1;

	Stmp2 = Sa32;
	Stmp3 = Sa33;
	Sa32 = Sv12 * Sa31;
	Sa33 = Sv13 * Sa31;
	Sa31 = Sv11 * Sa31;
	Stmp1 = Sv21 * Stmp2;
	Sa31 = Sa31 + Stmp1;
	Stmp1 = Sv31 * Stmp3;
	Sa31 = Sa31 + Stmp1;
	Stmp1 = Sv22 * Stmp2;
	Sa32 = Sa32 + Stmp1;
	Stmp1 = Sv32 * Stmp3;
	Sa32 = Sa32 + Stmp1;
	Stmp1 = Sv23 * Stmp2;
	Sa33 = Sa33 + Stmp1;
	Stmp1 = Sv33 * Stmp3;
	Sa33 = Sa33 + Stmp1;

	// Permute columns such that the singular values are sorted
	Stmp1 = Sa11 * Sa11;
	Stmp4 = Sa21 * Sa21;
	Stmp1 = Stmp1 + Stmp4;
	Stmp4 = Sa31 * Sa31;
	Stmp1 = Stmp1 + Stmp4;

	Stmp2 = Sa12 * Sa12;
	Stmp4 = Sa22 * Sa22;
	Stmp2 = Stmp2 + Stmp4;
	Stmp4 = Sa32 * Sa32;
	Stmp2 = Stmp2 + Stmp4;

	Stmp3 = Sa13 * Sa13;
	Stmp4 = Sa23 * Sa23;
	Stmp3 = Stmp3 + Stmp4;
	Stmp4 = Sa33 * Sa33;
	Stmp3 = Stmp3 + Stmp4;

	// Swap columns 1-2 if necessary
	bool bSwap = Stmp1 < Stmp2;
	MaskedSwap(bSwap, Sa11, Sa12);
	MaskedSwap(bSwap, Sa21, Sa22);
	MaskedSwap(bSwap, Sa31, Sa32);
	MaskedSwap(bSwap, Sv11, Sv12);
	MaskedSwap(bSwap, Sv21, Sv22);
	MaskedSwap(bSwap, Sv31, Sv32);
	MaskedSwap(bSwap, Stmp1, Stmp2);

	// If columns 1-2 have been swapped, negate 2nd column of A and V so that V is still a rotation
	Stmp5 = select(bSwap, -2.f, 0.f);
	Stmp4 = 1.f;
	Stmp4 = Stmp4 + Stmp5;

	Sa12 = Sa12 * Stmp4;
	Sa22 = Sa22 * Stmp4;
	Sa32 = Sa32 * Stmp4;

	Sv12 = Sv12 * Stmp4;
	Sv22 = Sv22 * Stmp4;
	Sv32 = Sv32 * Stmp4;

	// Swap columns 1-3 if necessary
	bSwap = Stmp1 < Stmp3;
	MaskedSwap(bSwap, Sa11, Sa13);
	MaskedSwap(bSwap, Sa21, Sa23);
	MaskedSwap(bSwap, Sa31, Sa33);
	MaskedSwap(bSwap, Sv11, Sv13);
	MaskedSwap(bSwap, Sv21, Sv23);
	MaskedSwap(bSwap, Sv31, Sv33);
	MaskedSwap(bSwap, Stmp1, Stmp3);

	// If columns 1-3 have been swapped, negate 1st column of A and V so that V is still a rotation
	Stmp5 = select(bSwap, -2.f, 0.f);
	Stmp4 = 1.f;
	Stmp4 = Stmp4 + Stmp5;

	Sa11 = Sa11 * Stmp4;
	Sa21 = Sa21 * Stmp4;
	Sa31 = Sa31 * Stmp4;

	Sv11 = Sv11 * Stmp4;
	Sv21 = Sv21 * Stmp4;
	Sv31 = Sv31 * Stmp4;

	// Swap columns 2-3 if necessary
	bSwap = Stmp2 < Stmp3;
	MaskedSwap(bSwap, Sa12, Sa13);
	MaskedSwap(bSwap, Sa22, Sa23);
	MaskedSwap(bSwap, Sa32, Sa33);
	MaskedSwap(bSwap, Sv12, Sv13);
	MaskedSwap(bSwap, Sv22, Sv23);
	MaskedSwap(bSwap, Sv32, Sv33);
	MaskedSwap(bSwap, Stmp2, Stmp3);

	// If columns 2-3 have been swapped, negate 3rd column of A and V so that V is still a rotation
	Stmp5 = select(bSwap, -2.f, 0.f);
	Stmp4 = 1.f;
	Stmp4 = Stmp4 + Stmp5;

	Sa13 = Sa13 * Stmp4;
	Sa23 = Sa23 * Stmp4;
	Sa33 = Sa33 * Stmp4;

	Sv13 = Sv13 * Stmp4;
	Sv23 = Sv23 * Stmp4;
	Sv33 = Sv33 * Stmp4;

	// Construct QR factorization of A*V (=U*D) using Givens rotations
	Su11 = 1.f;
	Su21 = 0.f;
	Su31 = 0.f;
	Su12 = 0.f;
	Su22 = 1.f;
	Su32 = 0.f;
	Su13 = 0.f;
	Su23 = 0.f;
	Su33 = 1.f;

	// First Givens rotation
	GivensQRFactorization(Sa11, Sa21, Sa11, Sa21, Sa12, Sa22, Sa13, Sa23, Su11, Su12, Su21, Su22, Su31, Su32);
	// Second Givens rotation
	GivensQRFactorization(Sa11, Sa31, Sa11, Sa31, Sa12, Sa32, Sa13, Sa33, Su11, Su13, Su21, Su23, Su31, Su33);
	// Third Givens rotation
	GivensQRFactorization(Sa22, Sa32, Sa21, Sa31, Sa22, Sa32, Sa23, Sa33, Su12, Su13, Su22, Su23, Su32, Su33);

	U[0] = Su11; U[1] = Su12; U[2] = Su13;
	U[3] = Su21; U[4] = Su22; U[5] = Su23;
	U[6] = Su31; U[7] = Su32; U[8] = Su33;
	Sigma[0] = Sa11;
	Sigma[1] = Sa22;
	Sigma[2] = Sa33;
	V[0] = Sv11; V[1] = Sv12; V[2] = Sv13;
	V[3] = Sv21; V[4] = Sv22; V[5] = Sv23;
	V[6] = Sv31; V[7] = Sv32; V[8] = Sv33;
}

// R = U V^T. Only Sigma[2] can be negative, so R is a proper rotation even for inverted F, as with the scalar PolarDecomposition.
static inline void ProductUVTranspose(const float U[9], const float V[9], float Rotation[9])
{
	for (uniform int32 Row = 0; Row < 3; ++Row)
	{
		for (uniform int32 Col = 0; Col < 3; ++Col)
		{
			Rotation[3 * Row + Col] = U[3 * Row] * V[3 * Col] + U[3 * Row + 1] * V[3 * Col + 1] + U[3 * Row + 2] * V[3 * Col + 2];
		}
	}
}

static inline void PolarRotation(const float F[9], float Rotation[9])
{
	float U[9];
	float Sigma[3];
	float V[9];
	SVD3x3(F, U, Sigma, V);
	ProductUVTranspose(U, V, Rotation);
}

// Same math as FGaussSeidelCorotatedTetrahedralConstraints::AddHyperelasticResidualAndHessian, vectorized over the incident
// elements of one particle. With Ds columns x_{k+1} - x_0 and g the gradient of F wrt the local vertex:
//   F = Ds DmInv,  P = 2 mu (F - R) + lambda (J - 1) cof(F)
//   Residual += Dt^2 V P g,  Hessian += Dt^2 V (2 mu |g|^2 I + lambda (cof(F) g)(cof(F) g)^T)
export void GSCorotatedAddResidualAndHessian(
	const uniform float PAndInvM[],		// FPAndInvM (x, y, z, invm) per particle
	const uniform int32 Mesh[],			// 4 particle indices per element
	const uniform float DmInverse[],	// 9 per element, row-major
	const uniform float Measure[],
	const uniform float Mu[],
	const uniform float Lambda[],
	const uniform int32 Elements[],		// incident element indices, before subtracting ElementOffset
	const uniform int32 LocalIndices[],	// local vertex index of the particle in each element
	const uniform int32 ElementOffset,
	const uniform int32 NumElements,
	const uniform float DtSquared,
	uniform float OutResidual[3],
	uniform float OutHessian[9])
{
	float Res0 = 0.f, Res1 = 0.f, Res2 = 0.f;
	float H00 = 0.f, H01 = 0.f, H02 = 0.f, H11 = 0.f, H12 = 0.f, H22 = 0.f;

	foreach (Index = 0 ... NumElements)
	{
		const int32 Element = Elements[Index] - ElementOffset;
		const int32 LocalIndex = LocalIndices[Index];

		// Each lane reads a different element and its particles, so these gathers are inherent
		#pragma ignore warning(perf)
		const int32 I0 = Mesh[4 * Element];
		#pragma ignore warning(perf)
		const float X0 = PAndInvM[4 * I0];
		#pragma ignore warning(perf)
		const float Y0 = PAndInvM[4 * I0 + 1];
		#pragma ignore warning(perf)
		const float Z0 = PAndInvM[4 * I0 + 2];
		float Ds[9];
		for (uniform int32 K = 0; K < 3; ++K)
		{
			#pragma ignore warning(perf)
			const int32 Ik = Mesh[4 * Element + 1 + K];
			#pragma ignore warning(perf)
			Ds[K] = PAndInvM[4 * Ik] - X0;
			#pragma ignore warning(perf)
			Ds[3 + K] = PAndInvM[4 * Ik + 1] - Y0;
			#pragma ignore warning(perf)
			Ds[6 + K] = PAndInvM[4 * Ik + 2] - Z0;
		}
		float DmInv[9];
		for (uniform int32 K = 0; K < 9; ++K)
		{
			#pragma ignore warning(perf)
			DmInv[K] = DmInverse[9 * Element + K];
		}
		float F[9];
		for (uniform int32 Row = 0; Row < 3; ++Row)
		{
			for (uniform int32 Col = 0; Col < 3; ++Col)
			{
				F[3 * Row + Col] = Ds[3 * Row] * DmInv[Col] + Ds[3 * Row + 1] * DmInv[3 + Col] + Ds[3 * Row + 2] * DmInv[6 + Col];
			}
		}

		float G0, G1, G2;
		if (LocalIndex == 0)
		{
			G0 = -(DmInv[0] + DmInv[3] + DmInv[6]);
			G1 = -(DmInv[1] + DmInv[4] + DmInv[7]);
			G2 = -(DmInv[2] + DmInv[5] + DmInv[8]);
		}
		else if (LocalIndex == 1)
		{
			G0 = DmInv[0];
			G1 = DmInv[1];
			G2 = DmInv[2];
		}
		else if (LocalIndex == 2)
		{
			G0 = DmInv[3];
			G1 = DmInv[4];
			G2 = DmInv[5];
		}
		else
		{
			G0 = DmInv[6];
			G1 = DmInv[7];
			G2 = DmInv[8];
		}

		// cof(F) = J F^-T
		float Cof[9];
		Cof[0] = F[4] * F[8] - F[7] * F[5];
		Cof[1] = F[6] * F[5] - F[3] * F[8];
		Cof[2] = F[3] * F[7] - F[6] * F[4];
		Cof[3] = F[7] * F[2] - F[1] * F[8];
		Cof[4] = F[0] * F[8] - F[6] * F[2];
		Cof[5] = F[6] * F[1] - F[0] * F[7];
		Cof[6] = F[1] * F[5] - F[4] * F[2];
		Cof[7] = F[3] * F[2] - F[0] * F[5];
		Cof[8] = F[0] * F[4] - F[3] * F[1];
		const float J = F[0] * Cof[0] + F[1] * Cof[1] + F[2] * Cof[2];

		float Rotation[9];
		PolarRotation(F, Rotation);

		#pragma ignore warning(perf)
		const float ElementMu = Mu[Element];
		#pragma ignore warning(perf)
		const float ElementLambda = Lambda[Element];
		#pragma ignore warning(perf)
		const float Coeff = DtSquared * Measure[Element];
		const float LambdaJ = ElementLambda * (J - 1.f);

		float PG[3];
		float CG[3];
		for (uniform int32 Row = 0; Row < 3; ++Row)
		{
			const float P0 = 2.f * ElementMu * (F[3 * Row] - Rotation[3 * Row]) + LambdaJ * Cof[3 * Row];
			const float P1 = 2.f * ElementMu * (F[3 * Row + 1] - Rotation[3 * Row + 1]) + LambdaJ * Cof[3 * Row + 1];
			const float P2 = 2.f * ElementMu * (F[3 * Row + 2] - Rotation[3 * Row + 2]) + LambdaJ * Cof[3 * Row + 2];
			PG[Row] = P0 * G0 + P1 * G1 + P2 * G2;
			CG[Row] = Cof[3 * Row] * G0 + Cof[3 * Row + 1] * G1 + Cof[3 * Row + 2] * G2;
		}
		Res0 += Coeff * PG[0];
		Res1 += Coeff * PG[1];
		Res2 += Coeff * PG[2];

		const float Diagonal = Coeff * 2.f * ElementMu * (G0 * G0 + G1 * G1 + G2 * G2);
		const float CoeffLambda = Coeff * ElementLambda;
		H00 += Diagonal + CoeffLambda * CG[0] * CG[0];
		H11 += Diagonal + CoeffLambda * CG[1] * CG[1];
		H22 += Diagonal + CoeffLambda * CG[2] * CG[2];
		H01 += CoeffLambda * CG[0] * CG[1];
		H02 += CoeffLambda * CG[0] * CG[2];
		H12 += CoeffLambda * CG[1] * CG[2];
	}

	OutResidual[0] = reduce_add(Res0);
	OutResidual[1] = reduce_add(Res1);
	OutResidual[2] = reduce_add(Res2);
	const uniform float S00 = reduce_add(H00);
	const uniform float S01 = reduce_add(H01);
	const uniform float S02 = reduce_add(H02);
	const uniform float S11 = reduce_add(H11);
	const uniform float S12 = reduce_add(H12);
	const uniform float S22 = reduce_add(H22);
	OutHessian[0] = S00; OutHessian[1] = S01; OutHessian[2] = S02;
	OutHessian[3] = S01; OutHessian[4] = S11; OutHessian[5] = S12;
	OutHessian[6] = S02; OutHessian[7] = S12; OutHessian[8] = S22;
}

// SVD and rotation of NumMatrices row-major 3x3 matrices, for tests and benchmarks. Any output may be NULL to skip it.
export void GSCorotatedSVD(
	const uniform float InF[],
	uniform float OutU[],
	uniform float OutSigma[],
	uniform float OutV[],
	uniform float OutRotation[],
	const uniform int32 NumMatrices)
{
	foreach (Index = 0 ... NumMatrices)
	{
		float F[9];
		for (uniform int32 K = 0; K < 9; ++K)
		{
			#pragma ignore warning(perf)
			F[K] = InF[9 * Index + K];
		}
		float U[9];
		float Sigma[3];
		float V[9];
		SVD3x3(F, U, Sigma, V);
		if (OutRotation != NULL)
		{
			float Rotation[9];
			ProductUVTranspose(U, V, Rotation);
			for (uniform int32 K = 0; K < 9; ++K)
			{
				#pragma ignore warning(perf)
				OutRotation[9 * Index + K] = Rotation[K];
			}
		}
		if (OutU != NULL)
		{
			for (uniform int32 K = 0; K < 9; ++K)
			{
				#pragma ignore warning(perf)
				OutU[9 * Index + K] = U[K];
			}
		}
		if (OutSigma != NULL)
		{
			for (uniform int32 K = 0; K < 3; ++K)
			{
				#pragma ignore warning(perf)
				OutSigma[3 * Index + K] = Sigma[K];
			}
		}
		if (OutV != NULL)
		{
			for (uniform int32 K = 0; K < 9; ++K)
			{
				#pragma ignore warning(perf)
				OutV[9 * Index + K] = V[K];
			}
		}
	}
}
