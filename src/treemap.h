#pragma once

#include <QList>
#include <QRectF>

// A squarified treemap (Bruls, Huizing and van Wijk): one rectangle per value,
// in the values' order, areas in proportion, each as close to square as the
// space allows. Values must be sorted, largest first.
QList<QRectF> squarify(const QList<double> &values, const QRectF &area);
