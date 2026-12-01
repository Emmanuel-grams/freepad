// Text lines with more room between them.
#pragma once
#include <QPlainTextDocumentLayout>
#include <QTextBlock>
#include <QTextLayout>

#include "../access.h"

class SpacedLayout : public QPlainTextDocumentLayout {
    Q_OBJECT
public:
    using QPlainTextDocumentLayout::QPlainTextDocumentLayout;
    QRectF blockBoundingRect(const QTextBlock& b) const override {
        QRectF r = QPlainTextDocumentLayout::blockBoundingRect(b);  // lays the block out if it has to
        if (access::opt().lineSpacing <= 100 || !b.isVisible()) return r;
        QTextLayout* l = b.layout();
        const int n = l->lineCount();
        if (!n) return r;
        const double extra = access::lineExtra(l->lineAt(0).height());
        double y = extra / 2;
        if (qAbs(l->lineAt(0).y() - y) > .01)
            for (int i = 0; i < n; ++i) {
                QTextLine line = l->lineAt(i);
                line.setPosition(QPointF(line.position().x(), y));
                y += line.height() + extra;
            }
        // what the base says is out of date now, or lacks what is below the last line
        const QTextLine last = l->lineAt(n - 1);
        double bottom = last.y() + last.height() + extra / 2;
        if (!b.next().isValid()) bottom += document()->documentMargin();
        r.setBottom(bottom);
        return r;
    }
    void relayout() {
        for (QTextBlock b = document()->begin(); b.isValid(); b = b.next()) b.layout()->clearLayout();
        emit documentSizeChanged(documentSize());
        emit update();
    }
};
