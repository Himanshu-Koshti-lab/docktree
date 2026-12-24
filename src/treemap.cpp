#include "treemap.h"

#include <algorithm>
#include <limits>

QList<QRectF> squarify(const QList<double> &values, const QRectF &area) {
    QList<QRectF> rects;
    double total = 0;
    for (double value : values)
        total += value;
    if (total <= 0 || area.width() <= 0 || area.height() <= 0)
        return QList<QRectF>(values.size());

    const double scale = area.width() * area.height() / total;
    QRectF left = area;
    for (qsizetype start = 0; start < values.size();) {
        const double side = std::min(left.width(), left.height());
        // Grow the row while its worst tile gets squarer.
        double sum = 0, worst = std::numeric_limits<double>::infinity();
        qsizetype end = start;
        for (; end < values.size(); ++end) {
            const double next = sum + values[end] * scale;
            const double largest = values[start] * scale, smallest = values[end] * scale;
            const double ratio = smallest <= 0 || side <= 0
                ? std::numeric_limits<double>::infinity()
                : std::max(side * side * largest / (next * next), next * next / (side * side * smallest));
            if (end > start && ratio > worst)
                break;
            worst = ratio;
            sum = next;
        }
        const double thickness = side > 0 ? sum / side : 0;
        double at = 0;
        for (qsizetype i = start; i < end; ++i) {
            const double length = thickness > 0 ? values[i] * scale / thickness : 0;
            if (left.width() >= left.height())
                rects << QRectF(left.x(), left.y() + at, thickness, length);
            else
                rects << QRectF(left.x() + at, left.y(), length, thickness);
            at += length;
        }
        if (left.width() >= left.height())
            left.setLeft(std::min(left.right(), left.left() + thickness));
        else
            left.setTop(std::min(left.bottom(), left.top() + thickness));
        start = end;
    }
    return rects;
}
