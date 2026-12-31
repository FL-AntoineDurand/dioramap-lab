// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#include "pca-impl.h"

void pca_cardano_eigenvalues(const double m[9], double out[3]) {
    pca_eigenvalues(m, out);
}

int pca_eigenvector_for_eigenvalue(const double m[9], double lambda, double out[3]) {
    return pca_eigenvector(m, lambda, out);
}

int pca_smallest_eigenvector(const double cov[9], double out[3]) {
    return pca_smallest(cov, out);
}
