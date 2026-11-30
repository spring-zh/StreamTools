#pragma once
#include "rawformat.h"
#include <optional>
class QWidget;
namespace bitscope {
std::optional<RawVideoFormat> configureRawVideo(QWidget *parent, const QString &path,
                                               const std::optional<RawVideoFormat> &initial = {});
}
