pragma Singleton

import QtQuick
import "DesktopLayout.js" as Pure

QtObject {
    readonly property int gridTop: Pure.GRID_TOP
    readonly property int gridBottom: Pure.GRID_BOTTOM
    readonly property int gridSide: Pure.GRID_SIDE

    function screenMetrics(dock, name) { return Pure.screenMetrics(dock, name); }
    function positionKey(screenName, name) { return Pure.positionKey(screenName, name); }
    function rectanglesOverlap(x, y, width, height, r, gap) { return Pure.rectanglesOverlap(x, y, width, height, r, gap); }
    function widgetRects(ctx, screenName) { return Pure.widgetRects(ctx, screenName); }
    function dockRect(ctx, screenName, screenW, screenH) { return Pure.dockRect(ctx, screenName, screenW, screenH); }
    function barBottom(ctx) { return Pure.barBottom(ctx); }
    function freeBottom(ctx, screenName, screenW, screenH, x0, x1) { return Pure.freeBottom(ctx, screenName, screenW, screenH, x0, x1); }
    function blockers(ctx, screenName, screenW, screenH) { return Pure.blockers(ctx, screenName, screenW, screenH); }
    function placeNear(w, h, px, py, ctx, screenName, screenW, screenH) { return Pure.placeNear(w, h, px, py, ctx, screenName, screenW, screenH); }
    function collidesWithWidget(ctx, x, y, screenName) { return Pure.collidesWithWidget(ctx, x, y, screenName); }
    function collidesWithDock(ctx, x, y, screenName, screenW, screenH) { return Pure.collidesWithDock(ctx, x, y, screenName, screenW, screenH); }
    function gridCells(screenW, screenH, metrics) { return Pure.gridCells(screenW, screenH, metrics); }
    function isCellFree(ctx, metrics, cell, screenName, screenW, screenH, occupied) { return Pure.isCellFree(ctx, metrics, cell, screenName, screenW, screenH, occupied); }
    function computeLayout(ctx, items, places, screenName, screenW, screenH) { return Pure.computeLayout(ctx, items, places, screenName, screenW, screenH); }
    function nearestFreePlace(ctx, name, screenName, x, y, screenW, screenH, layout) { return Pure.nearestFreePlace(ctx, name, screenName, x, y, screenW, screenH, layout); }
    function pointOverWidget(rects, x, y) { return Pure.pointOverWidget(rects, x, y); }
}
