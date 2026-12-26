import QtQuick 2.9
import QtTest 1.2
import "../../qmlcomponents" as Components

Item {
    width: 1100
    height: 480
    Components.ImageCardGrid {
        id: grid
        width: 780
        height: 420
    }
    TestCase {
        name: "ImageGrid"
        when: windowShown

        function init() {
            grid.width = 780
            grid.pageIndex = 0
            var entries = []
            for (var i = 0; i < 13; ++i)
                entries.push({name: "Board " + i, description: "Test board", icon: ""})
            grid.displayEntries = entries
        }

        function test_page_navigation() {
            compare(grid.pageCount, 3)
            waitForRendering(grid)
            var middle = grid.width / 2
            var y = grid.height - 20
            mouseClick(grid, middle, y)
            compare(grid.pageIndex, 1)
            mouseClick(grid, middle + 80, y)
            compare(grid.pageIndex, 2)
            mouseClick(grid, middle + 80, y)
            compare(grid.pageIndex, 2)
            mouseClick(grid, middle - 80, y)
            compare(grid.pageIndex, 1)
            mouseClick(grid, middle - 40, y)
            compare(grid.pageIndex, 0)
        }

        function test_no_side_rail_or_wrapped_column() {
            for (var width of [390, 520, 640, 780, 781, 1024]) {
                grid.width = width
                compare(grid.gridWidth, width)
                var columns = grid.columnCount
                var used = grid.cardWidth * columns + (columns - 1) * 10
                verify(used <= width && width - used < columns)
                compare(grid.cardWidth, Math.floor(grid.cardWidth))
            }
        }
    }
}
