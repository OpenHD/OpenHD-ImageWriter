import QtQuick 2.9
import QtQuick.Controls 2.2
import QtQuick.Layouts 1.3

Rectangle {
    id: card
    property string title
    property string sizeText
    property url iconSource
    property bool editable: false
    property alias controls: sliderSlot.data

    implicitHeight: contents.implicitHeight + 16
    height: implicitHeight
    radius: 11
    color: "#102632"
    border.color: "#29485a"

    ColumnLayout {
        id: contents
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 14
        anchors.topMargin: 8
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Layout.minimumHeight: 44
            spacing: 12

            Item {
                Layout.preferredWidth: 28
                Layout.preferredHeight: 30

                Image {
                    anchors.fill: parent
                    visible: card.iconSource.toString() !== ""
                    source: card.iconSource
                    fillMode: Image.PreserveAspectFit
                }

                Canvas {
                    anchors.fill: parent
                    visible: card.iconSource.toString() === ""
                    onPaint: {
                        var ctx = getContext("2d")
                        ctx.clearRect(0, 0, width, height)
                        ctx.strokeStyle = "#ffa53c"
                        ctx.lineWidth = 2.4
                        ctx.beginPath()
                        ctx.ellipse(2, 3, width - 4, 9)
                        ctx.moveTo(2, 8)
                        ctx.lineTo(2, 22)
                        ctx.quadraticCurveTo(width / 2, 33, width - 2, 22)
                        ctx.lineTo(width - 2, 8)
                        ctx.moveTo(2, 15)
                        ctx.quadraticCurveTo(width / 2, 26, width - 2, 15)
                        ctx.stroke()
                    }
                }
            }

            ColumnLayout {
                Layout.preferredWidth: 112
                spacing: 1
                Label { text: card.title; color: "#99b5c6"; font.pixelSize: 11 }
                Label {
                    text: card.sizeText
                    font.pixelSize: 22
                    font.bold: true
                    color: "#f3f7fa"
                }
            }

            Item { Layout.fillWidth: true; visible: !card.editable }

            RowLayout {
                id: sliderSlot
                Layout.fillWidth: true
                Layout.leftMargin: 8
                visible: card.editable
            }
        }
    }
}
