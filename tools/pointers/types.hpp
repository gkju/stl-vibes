#pragma once

struct file;

// Writes down where container types are spelled out, and which of those places
// have to change together.
void collect_types(file& f);
