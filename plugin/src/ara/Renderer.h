#pragma once

#include "Models.h"

namespace vocal
{
/** Applies an edit document to a take's original audio (background thread).
    Returns nullptr if shouldCancel() became true part-way through. */
std::shared_ptr<const vc::AudioBuffer> renderModification (const SourceData& source,
                                                           const vc::EditDocument& edits,
                                                           const std::function<bool()>& shouldCancel);
} // namespace vocal
