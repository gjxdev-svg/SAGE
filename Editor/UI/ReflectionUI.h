#pragma once

#include "Scene/Reflection.h"

// Draws an ImGui editor widget for one reflected field. 'object' points at the component struct.
// Returns true if the user changed the value this frame.
bool DrawFieldEditor(const Sage::FieldDesc& field, void* object);