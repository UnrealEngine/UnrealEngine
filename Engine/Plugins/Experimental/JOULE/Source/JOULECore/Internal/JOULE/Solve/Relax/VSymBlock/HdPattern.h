// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	// Typical compressed sparse row
	struct FUpperCsr
	{
		/** Entry offset where each row starts (length N+1) */
		std::vector<int32> RowPtr;

		/** Column of each entry, ascending within a row */
		std::vector<int32> Col;

		/** Value of each entry */
		std::vector<double> Val;
	};

	inline FUpperCsr ToUpperCsr(const SpMat& H)
	{
		const int32 N = static_cast<int32>(H.rows());
		FUpperCsr C;
		C.RowPtr.assign(N + 1, 0);

		for (int32 k = 0; k < H.outerSize(); ++k)
		{
			for (SpMat::InnerIterator It(H, k); It; ++It)
			{
				// entry (row,k), upper -> CSR row = It.row()
				if (k >= It.row())
				{
					++C.RowPtr[It.row() + 1];
				}
			}
		}

		for (int32 r = 0; r < N; ++r)
		{
			C.RowPtr[r + 1] += C.RowPtr[r];
		}

		const int32 Nnz = C.RowPtr[N];
		C.Col.resize(Nnz);
		C.Val.resize(Nnz);
		std::vector<int32> Cur(C.RowPtr.begin(), C.RowPtr.end() - 1);

		// k ascending -> cols within each row come out sorted.
		for (int32 k = 0; k < H.outerSize(); ++k)
		{
			for (SpMat::InnerIterator It(H, k); It; ++It)
			{
				if (k >= It.row())
				{
					int32 r = It.row();
					C.Col[Cur[r]] = k;
					C.Val[Cur[r]] = It.value();
					++Cur[r];
				}
			}
		}

		return C;
	}

	inline void MeshTriDofs(const FMesh& Mesh, int32 Tri, int32 Dof[6])
	{
		const int32 i = Mesh.F(Tri, 0);
		const int32 j = Mesh.F(Tri, 1);
		const int32 k = Mesh.F(Tri, 2);
		Dof[0] = 2 * i;
		Dof[1] = 2 * i + 1;
		Dof[2] = 2 * j;
		Dof[3] = 2 * j + 1;
		Dof[4] = 2 * k;
		Dof[5] = 2 * k + 1;
	}

	inline void AirTriDofs(const FMesh& Air, const VecXi& L2G, int32 Tri, int32 Dof[6])
	{
		const int32 gi = L2G(Air.F(Tri, 0));
		const int32 gj = L2G(Air.F(Tri, 1));
		const int32 gk = L2G(Air.F(Tri, 2));
		Dof[0] = 2 * gi;
		Dof[1] = 2 * gi + 1;
		Dof[2] = 2 * gj;
		Dof[3] = 2 * gj + 1;
		Dof[4] = 2 * gk;
		Dof[5] = 2 * gk + 1;
	}

	inline void AddTriStructure(const int32 Dof[6], const std::vector<char>& IsFixed, std::vector<Trip>& Triplets)
	{
		for (int32 p = 0; p < 6; ++p)
		{
			for (int32 q = 0; q < 6; ++q)
			{
				if (!IsFixed[Dof[p]] && !IsFixed[Dof[q]])
				{
					Triplets.emplace_back(Dof[p], Dof[q], 1.0);
				}
			}
		}
	}

	inline int32 FindCsrEntry(const FUpperCsr& Pattern, int32 Row, int32 Col)
	{
		int32 Lo = Pattern.RowPtr[Row];
		int32 Hi = Pattern.RowPtr[Row + 1];
		while (Lo < Hi)
		{
			const int32 Mid = (Lo + Hi) / 2;
			if (Pattern.Col[Mid] < Col)
			{
				Lo = Mid + 1;
			}
			else
			{
				Hi = Mid;
			}
		}

		return (Lo < Pattern.RowPtr[Row + 1] && Pattern.Col[Lo] == Col) ? Lo : -1;
	}

	inline void CountTriContributions(const int32 Dof[6], const std::vector<char>& IsFixed, const FUpperCsr& Pattern, std::vector<int32>& Count)
	{
		for (int32 p = 0; p < 6; ++p)
		{
			for (int32 q = 0; q < 6; ++q)
			{
				if (Dof[p] <= Dof[q] && !IsFixed[Dof[p]] && !IsFixed[Dof[q]])
				{
					const int32 Entry = FindCsrEntry(Pattern, Dof[p], Dof[q]);
					if (Entry >= 0)
					{
						++Count[Entry];
					}
				}
			}
		}
	}

	inline void FillTriContributions(const int32 Dof[6], const std::vector<char>& IsFixed, const FUpperCsr& Pattern,
	                                 std::vector<int32>& Cursor, std::vector<int32>& OutRef, int32 BaseSlot, int32 Tri)
	{
		for (int32 p = 0; p < 6; ++p)
		{
			for (int32 q = 0; q < 6; ++q)
			{
				if (Dof[p] <= Dof[q] && !IsFixed[Dof[p]] && !IsFixed[Dof[q]])
				{
					const int32 Entry = FindCsrEntry(Pattern, Dof[p], Dof[q]);
					if (Entry >= 0)
					{
						OutRef[Cursor[Entry]++] = BaseSlot + Tri * 36 + p * 6 + q;
					}
				}
			}
		}
	}
}
