//============================================================================
//  The contents of this file are covered by the Viskores license. See
//  LICENSE.txt for details.
//
//  By contributing to this file, all contributors agree to the Developer
//  Certificate of Origin Version 1.1 (DCO 1.1) as stated in DCO.txt.
//============================================================================

#include <mpi.h>
#include <stdio.h>

int main(int argc, char* argv[])
{
  int provided;
  if (MPI_Init_thread(&argc, &argv, MPI_THREAD_FUNNELED, &provided) != MPI_SUCCESS)
    return 1;

  int rank, size;
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm_size(MPI_COMM_WORLD, &size);
  printf("MPI smoke test: rank %d of %d, thread support %d\n", rank, size, provided);
  if (size != 3 || provided < MPI_THREAD_FUNNELED)
  {
    MPI_Finalize();
    return 1;
  }

  int rankMask = 1 << rank;
  int worldMask = 0;
  MPI_Allreduce(&rankMask, &worldMask, 1, MPI_INT, MPI_BOR, MPI_COMM_WORLD);
  MPI_Finalize();
  return worldMask == 7 ? 0 : 1;
}
