/* CSS transforms (css-transforms-1 and -2): the matrix of a box, from `transform`, `translate`,
 * `rotate`, `scale`, `transform-origin`, and the perspective a parent gives its children.
 *
 * The matrix is 4x4, column-major (m[column * 4 + row]), as CSS writes matrix3d(). The reference
 * box is the border box (transform-box: border-box). transform-style: preserve-3d makes a stacking
 * context whose children paint back to front in a BSP tree of their planes (nested preserve-3d children
 * extend the same context); a plane that crosses another is split, and each piece painted under a polygon
 * clip (display_list.cc). The ordering looks along the z axis (a perspective does not move the eye). */
#pragma once

#include "../layout/layout.h"

namespace veyra::css {

struct Matrix {
    double m[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

    static Matrix identity() { return Matrix(); }
    static Matrix translation(double x, double y, double z = 0);
    /* a * b: b is applied first */
    friend Matrix operator*(const Matrix &a, const Matrix &b);
    bool is_identity() const;
    bool is_2d() const; /* no z, perspective: the affine matrix(a, b, c, d, e, f) form is exact */
    /* x, y of a point mapped through the matrix, with the perspective divide; false if w <= 0 */
    bool map(double x, double y, double &ox, double &oy) const;
};

/* The box's own transform in the coordinates the box is painted in (origin applied), or false if
   it has none. */
bool transform_matrix(const ComputedStyle &style, const Rect &border_box, Matrix &out);

/* The perspective the box gives its children (about its perspective-origin), or false if none. */
bool perspective_matrix(const ComputedStyle &style, const Rect &border_box, Matrix &out);

/* a transform-origin / perspective-origin / shape position value, in px from the box's top-left */
void resolve_origin(const Value &v, const Rect &box, double &x, double &y, double &z);

/* the bounding rectangle of `r` after the matrix (for hit testing and invalidation) */
Rect transformed_bounds(const Matrix &m, const Rect &r);

} // namespace veyra::css
