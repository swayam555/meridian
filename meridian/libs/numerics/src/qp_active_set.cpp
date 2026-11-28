// Goldfarb-Idnani dual active-set QP (Math. Programming 27, 1983) and the simplex/box projections.
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

#include "meridian/numerics/qp.hpp"

namespace meridian::numerics {

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();
inline std::size_t ix(int i) { return static_cast<std::size_t>(i); }

// One Givens rotation (c, s) with G = [[c, -s], [s, c]], chosen so that G'(a, b) = (hypot(a, b), 0).
struct Givens {
    double c = 1.0, s = 0.0, r = 0.0;
};
Givens make_givens(double a, double b) {
    Givens g;
    g.r = std::hypot(a, b);
    if (g.r > 0.0) {
        g.c = a / g.r;
        g.s = b / g.r;
    }
    return g;
}
void rotate_cols(Mat& j, int c0, int c1, const Givens& g) {  // J <- J G on columns (c0, c1)
    for (int k = 0; k < j.rows; ++k) {
        const double a = j(k, c0), b = j(k, c1);
        j(k, c0) = g.c * a + g.s * b;
        j(k, c1) = -g.s * a + g.c * b;
    }
}

struct Constraint {
    const double* row;  // n entries
    double b;
    bool equality;
};

class GiSolver {
  public:
    GiSolver(Mat j, int n, int me, std::vector<Constraint> cons)
        : J_(std::move(j)), R_(n, n), n_(n), me_(me), cons_(std::move(cons)) {}

    // Runs the algorithm from the unconstrained minimiser x. Returns the status; fills u_ (per constraint).
    QpStatus run(Vec& x, int& iters, int max_iters) {
        const int total = static_cast<int>(cons_.size());
        std::vector<char> active(ix(total), 0);
        mult_.assign(ix(total), 0.0);
        int next_eq = 0;
        for (;;) {
            if (++iters > max_iters) return QpStatus::MaxIter;
            int p = -1;
            if (next_eq < me_) {  // equalities are the first me_ constraints and are added first
                p = next_eq++;
            } else {
                double worst = 0;
                for (int c = 0; c < total; ++c) {
                    if (cons_[ix(c)].equality || active[ix(c)]) continue;
                    double nrm = 0, mag = std::fabs(cons_[ix(c)].b), s = -cons_[ix(c)].b;
                    for (int k = 0; k < n_; ++k) {
                        const double t = cons_[ix(c)].row[k] * x[ix(k)];
                        s += t;
                        mag += std::fabs(t);
                        nrm += cons_[ix(c)].row[k] * cons_[ix(c)].row[k];
                    }
                    if (s < -1e-12 * (1.0 + mag)) {
                        const double sc = s / std::max(std::sqrt(nrm), 1e-300);
                        if (sc < worst) {
                            worst = sc;
                            p = c;
                        }
                    }
                }
            }
            if (p < 0) return QpStatus::Solved;
            const QpStatus st = add_constraint(p, x, active, iters, max_iters);
            if (st != QpStatus::Solved) return st;
        }
    }
    [[nodiscard]] const Vec& multipliers() const { return mult_; }

  private:
    // Brings constraint p into the active set (possibly after dropping others), updating x.
    QpStatus add_constraint(int p, Vec& x, std::vector<char>& active, int& iters, int max_iters) {
        const Constraint& cp = cons_[ix(p)];
        Vec np(cp.row, cp.row + n_);
        double bp = cp.b, sg = 1.0, s = -bp;
        for (int k = 0; k < n_; ++k) s += np[ix(k)] * x[ix(k)];
        if (cp.equality && s > 0) {
            sg = -1.0;
            for (double& v : np) v = -v;
            bp = -bp;
            s = -s;
        }
        double up = 0.0, mag = std::fabs(bp);
        for (int k = 0; k < n_; ++k) mag += std::fabs(np[ix(k)] * x[ix(k)]);
        Vec d(ix(n_)), z(ix(n_)), r(ix(q_));
        for (;;) {
            if (++iters > max_iters) return QpStatus::MaxIter;
            for (int j = 0; j < n_; ++j) {  // d = J' np
                double t = 0;
                for (int k = 0; k < n_; ++k) t += J_(k, j) * np[ix(k)];
                d[ix(j)] = t;
            }
            double dd = 0, zn = 0;
            for (int j = 0; j < n_; ++j) dd += d[ix(j)] * d[ix(j)];
            for (int j = q_; j < n_; ++j) zn += d[ix(j)] * d[ix(j)];
            const bool dependent = !(zn > 1e-14 * dd);
            std::fill(z.begin(), z.end(), 0.0);
            if (!dependent) {
                for (int k = 0; k < n_; ++k) {
                    double t = 0;
                    for (int j = q_; j < n_; ++j) t += J_(k, j) * d[ix(j)];
                    z[ix(k)] = t;
                }
            }
            r.assign(ix(q_), 0.0);  // R r = d[0:q]
            for (int i = q_ - 1; i >= 0; --i) {
                double t = d[ix(i)];
                for (int k = i + 1; k < q_; ++k) t -= R_(i, k) * r[ix(k)];
                r[ix(i)] = t / R_(i, i);
            }
            double t1 = kInf;
            int drop = -1;
            for (int j = 0; j < q_; ++j) {
                if (!cons_[ix(idx_[ix(j)])].equality && r[ix(j)] > 0) {
                    const double v = std::max(u_[ix(j)], 0.0) / r[ix(j)];
                    if (v < t1) {
                        t1 = v;
                        drop = j;
                    }
                }
            }
            const double t2 = dependent ? kInf : -s / zn;
            if (t1 == kInf && t2 == kInf) {
                if (cp.equality && std::fabs(s) <= 1e-10 * (1.0 + mag)) {  // redundant, consistent equality
                    return QpStatus::Solved;
                }
                return QpStatus::PrimalInfeasible;
            }
            const double t = std::min(t1, t2);
            if (!dependent) {
                for (int k = 0; k < n_; ++k) x[ix(k)] += t * z[ix(k)];
                s += t * zn;
            }
            for (int j = 0; j < q_; ++j) u_[ix(j)] -= t * r[ix(j)];
            up += t;
            if (t2 <= t1) {
                insert(p, d, sg, up);
                active[ix(p)] = 1;
                return QpStatus::Solved;
            }
            active[ix(idx_[ix(drop)])] = 0;
            mult_[ix(idx_[ix(drop)])] = 0.0;
            remove(drop);
        }
    }

    void insert(int p, Vec d, double sg, double up) {
        for (int j = n_ - 1; j > q_; --j) {
            if (d[ix(j)] == 0.0) continue;
            const Givens g = make_givens(d[ix(j - 1)], d[ix(j)]);
            rotate_cols(J_, j - 1, j, g);
            d[ix(j - 1)] = g.r;
            d[ix(j)] = 0.0;
        }
        for (int i = 0; i <= q_; ++i) R_(i, q_) = d[ix(i)];
        idx_.push_back(p);
        sign_.push_back(sg);
        u_.push_back(up);
        ++q_;
        sync();
    }

    void remove(int l) {
        for (int i = l; i < q_ - 1; ++i) {
            for (int k = 0; k < q_; ++k) R_(k, i) = R_(k, i + 1);
        }
        for (int k = 0; k < q_; ++k) R_(k, q_ - 1) = 0.0;
        idx_.erase(idx_.begin() + l);
        sign_.erase(sign_.begin() + l);
        u_.erase(u_.begin() + l);
        for (int i = l; i < q_ - 1; ++i) {
            const Givens g = make_givens(R_(i, i), R_(i + 1, i));
            for (int k = i; k < q_ - 1; ++k) {
                const double a = R_(i, k), b = R_(i + 1, k);
                R_(i, k) = g.c * a + g.s * b;
                R_(i + 1, k) = -g.s * a + g.c * b;
            }
            R_(i + 1, i) = 0.0;
            rotate_cols(J_, i, i + 1, g);
        }
        for (int k = 0; k < q_; ++k) R_(q_ - 1, k) = 0.0;
        --q_;
        sync();
    }

    // Mirror the active multipliers into mult_ in constraint order (sign-adjusted back to the original row).
    void sync() {
        for (int j = 0; j < q_; ++j) mult_[ix(idx_[ix(j)])] = sign_[ix(j)] * std::max(u_[ix(j)], cons_[ix(idx_[ix(j)])].equality ? -kInf : 0.0);
    }

  public:
    void finalise_multipliers() { sync(); }

  private:
    Mat J_, R_;
    int n_, me_, q_ = 0;
    std::vector<Constraint> cons_;
    std::vector<int> idx_;
    Vec sign_, u_, mult_;
};

}  // namespace

QpResult qp_active_set(const Mat& G, const Vec& g, const Mat& CE, const Vec& ce, const Mat& CI, const Vec& ci) {
    QpResult res;
    const int n = static_cast<int>(g.size());
    const int me = static_cast<int>(ce.size()), mi = static_cast<int>(ci.size());
    const bool bad = n == 0 || G.rows != n || G.cols != n || CE.rows != me || CI.rows != mi ||
                     (me > 0 && CE.cols != n) || (mi > 0 && CI.cols != n);
    if (bad) return res;
    for (double v : G.a) {
        if (!std::isfinite(v)) return res;
    }
    const auto chol = cholesky(G);
    if (!chol) return res;
    const Mat& L = *chol;
    Mat J(n, n);  // J = L^{-T}, so that J' G J = I
    for (int c = 0; c < n; ++c) {  // column c of L^{-1} by forward substitution
        for (int i = 0; i < n; ++i) {
            double t = i == c ? 1.0 : 0.0;
            for (int k = 0; k < i; ++k) t -= L(i, k) * J(c, k);
            J(c, i) = t / L(i, i);
        }
    }
    Vec negg(g);
    for (double& v : negg) v = -v;
    res.x = cholesky_solve(L, negg);
    std::vector<Constraint> cons;
    for (int i = 0; i < me; ++i) cons.push_back({&CE.a[ix(i * n)], ce[ix(i)], true});
    for (int i = 0; i < mi; ++i) cons.push_back({&CI.a[ix(i * n)], ci[ix(i)], false});
    GiSolver gi(J, n, me, cons);
    res.status = gi.run(res.x, res.iters, 50 * (me + mi + n) + 1000);
    res.y.assign(ix(me + mi), 0.0);
    if (res.status == QpStatus::Solved) {
        gi.finalise_multipliers();
        res.y = gi.multipliers();
    }
    double viol = 0;
    for (int c = 0; c < me + mi; ++c) {
        double s = -cons[ix(c)].b;
        for (int k = 0; k < n; ++k) s += cons[ix(c)].row[k] * res.x[ix(k)];
        viol = std::max(viol, cons[ix(c)].equality ? std::fabs(s) : -s);
    }
    res.prim_res = viol;
    const Vec gx = matvec(G, res.x);
    double dres = 0;
    for (int k = 0; k < n; ++k) {
        double t = gx[ix(k)] + g[ix(k)];
        for (int c = 0; c < me + mi; ++c) t -= res.y[ix(c)] * cons[ix(c)].row[k];
        dres = std::max(dres, std::fabs(t));
    }
    res.dual_res = dres;
    res.obj = 0.5 * dot(res.x, gx) + dot(g, res.x);
    return res;
}

Vec project_simplex(std::span<const double> v, double z) {
    if (v.empty() || !(z > 0)) throw std::invalid_argument("project_simplex: need a non-empty v and z > 0");
    Vec u(v.begin(), v.end());
    std::sort(u.begin(), u.end(), std::greater<>());
    double cum = 0, theta = 0;
    for (std::size_t j = 0; j < u.size(); ++j) {
        cum += u[j];
        const double th = (cum - z) / static_cast<double>(j + 1);
        if (u[j] - th > 0) theta = th;
        else break;
    }
    Vec w(v.size());
    for (std::size_t i = 0; i < v.size(); ++i) w[i] = std::max(v[i] - theta, 0.0);
    return w;
}

Vec project_box(std::span<const double> v, std::span<const double> lo, std::span<const double> hi) {
    if (v.size() != lo.size() || v.size() != hi.size()) throw std::invalid_argument("project_box: size mismatch");
    Vec w(v.size());
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (lo[i] > hi[i]) throw std::invalid_argument("project_box: lo > hi");
        w[i] = std::min(std::max(v[i], lo[i]), hi[i]);
    }
    return w;
}

}  // namespace meridian::numerics
