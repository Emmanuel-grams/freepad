// compiled for processors with AVX2; only called on those
#include "mathnet.h"
#define KERNELS kernelsAvx2
#include "mathnet_kernels.inc"
