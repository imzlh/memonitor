#pragma once

#include <QDialogButtonBox>
#include <QEvent>
#include <QMap>
#include <QPushButton>

namespace memonitor {

class DialogButtonBox final : public QDialogButtonBox {
public:
    using QDialogButtonBox::QDialogButtonBox;

    void setButtonText(StandardButton standardButton, const QString& text)
    {
        captions_.insert(standardButton, text);
        if (auto* standard = button(standardButton)) {
            standard->setText(text);
        }
    }

protected:
    void changeEvent(QEvent* event) override
    {
        QDialogButtonBox::changeEvent(event);
        if (event->type() == QEvent::StyleChange || event->type() == QEvent::LanguageChange) {
            for (auto caption = captions_.cbegin(); caption != captions_.cend(); ++caption) {
                if (auto* standard = button(caption.key())) {
                    standard->setText(caption.value());
                }
            }
        }
    }

private:
    QMap<StandardButton, QString> captions_;
};

} // namespace memonitor
