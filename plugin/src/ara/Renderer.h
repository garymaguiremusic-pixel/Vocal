#pragma once

#include "Models.h"

namespace vocal
{
/** Applies an edit document to a take (background thread). Returns nullptr
    if shouldCancel() became true part-way through, or if the take has no
    analysis yet. */
std::unique_ptr<RenderedData> renderModification (const SourceData& source,
                                                  const vc::EditDocument& edits,
                                                  const std::function<bool()>& shouldCancel);
} // namespace vocal
