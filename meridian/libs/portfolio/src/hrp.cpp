#include "meridian/portfolio/hrp.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "meridian/portfolio/constraints.hpp"

namespace meridian::portfolio {
namespace {

using numerics::Mat;
using numerics::Vec;

inline std::size_t ix(int i) { return static_cast<std::size_t>(i); }

using Key = std::tuple<double, double, int>;  // label-independent ordering of assets (index only breaks exact ties)

struct Cluster {
    std::vector<int> leaves;
    Key key;
    bool alive = true;
};

void check_variances(const Mat& cov) {
    detail::check_cov(cov, "hrp");
    for (int i = 0; i < cov.rows; ++i) {
        if (!(cov(i, i) > 0)) throw std::invalid_argument("hrp: variances must be positive");
    }
}

// Variance of the inverse-variance portfolio on order[first, last).
double cluster_variance(const Mat& cov, const std::vector<int>& order, std::size_t first, std::size_t last) {
    double total = 0.0;
    for (std::size_t a = first; a < last; ++a) total += 1.0 / cov(order[a], order[a]);
    double v = 0.0;
    for (std::size_t a = first; a < last; ++a) {
        const int i = order[a];
        for (std::size_t b = first; b < last; ++b) {
            const int j = order[b];
            v += cov(i, j) / (cov(i, i) * cov(j, j));
        }
    }
    return v / (total * total);
}

}  // namespace

std::vector<int> hrp_order(const Mat& cov) {
    check_variances(cov);
    const int n = cov.rows;
    Mat d(n, n);  // single-linkage distance between the clusters stored at each slot
    std::vector<Cluster> cl(ix(n));
    for (int i = 0; i < n; ++i) {
        double row = 0.0;
        for (int j = 0; j < n; ++j) row += cov(i, j);
        cl[ix(i)] = {{i}, {cov(i, i), row, i}, true};
        for (int j = 0; j < n; ++j) {
            const double rho = std::clamp(cov(i, j) / std::sqrt(cov(i, i) * cov(j, j)), -1.0, 1.0);
            d(i, j) = std::sqrt(0.5 * (1.0 - rho));
        }
    }
    for (int merge = 0; merge + 1 < n; ++merge) {
        int a = -1, b = -1;
        for (int i = 0; i < n; ++i) {
            if (!cl[ix(i)].alive) continue;
            for (int j = i + 1; j < n; ++j) {
                if (cl[ix(j)].alive && (a < 0 || d(i, j) < d(a, b))) {
                    a = i;
                    b = j;
                }
            }
        }
        Cluster& left = cl[ix(a)];
        Cluster& right = cl[ix(b)];
        if (right.key < left.key) {
            std::swap(left.leaves, right.leaves);
            std::swap(left.key, right.key);
        }
        left.leaves.insert(left.leaves.end(), right.leaves.begin(), right.leaves.end());
        right.alive = false;
        for (int k = 0; k < n; ++k) d(a, k) = d(k, a) = std::min(d(a, k), d(b, k));
    }
    for (const Cluster& c : cl) {
        if (c.alive) return c.leaves;
    }
    return {};
}

Vec hrp(const Mat& cov) {
    const std::vector<int> order = hrp_order(cov);
    Vec w(order.size(), 1.0);
    std::vector<std::pair<std::size_t, std::size_t>> todo{{0, order.size()}};
    while (!todo.empty()) {
        const auto [first, last] = todo.back();
        todo.pop_back();
        if (last - first < 2) continue;
        const std::size_t mid = first + (last - first) / 2;
        const double v1 = cluster_variance(cov, order, first, mid), v2 = cluster_variance(cov, order, mid, last);
        const double sum = v1 + v2;
        const double alpha = sum > 0 ? v2 / sum : 0.5;  // = 1 - v1 / (v1 + v2)
        for (std::size_t a = first; a < last; ++a) w[ix(order[a])] *= a < mid ? alpha : 1.0 - alpha;
        todo.emplace_back(first, mid);
        todo.emplace_back(mid, last);
    }
    return w;
}

}  // namespace meridian::portfolio
