#ifndef STACKS_H
#define STACKS_H

#include <QString>

/*
    STACKS -- STORAGE.

    A stack is a group of images the user has put together (Edit > Stack > Group into
    Stack): shown in the grid as one run of cells joined by the stack rail
    (IconViewDelegate), and kept together under any sort (SortFilter::lessThan). The
    first member, position 0, is the stack's TOP: the image the whole stack sorts on.

    WHERE IT LIVES: each member's own XMP sidecar, one attribute,

        winnow:Stack="<id>:<pos>"

    id   a random 16-hex-digit token shared by every member of the stack. Membership is
         simply "the loaded images whose sidecars carry the same id" -- there is no
         central list, so a stack moves, renames and copies with its files, and works
         the same in Folders and in the Library (any folders).
    pos  the member's place in the stack, 0 = top. Gaps are fine (Remove from Stack
         does not renumber): only the order matters, and the lowest present is the top.

    The catalog mirrors it (image.stack / image.stack_pos, schema 40) so a Library row
    served from the index has it without re-reading the sidecar, as with versions.

    A VERSION is in its master's stack: it has no sidecar of its own, and its row copies
    the master's metadata (DataModel::fillVersionRow). A raw+JPG pair is two files, so
    both sidecars carry the attribute, with the same position.

    THREADING. Stacks::write holds FileOps::sidecarLock for the read-modify-write, like
    every other sidecar writer.
*/

struct StackRef
{
    QString id;             // "" = not in a stack
    int pos = 0;            // 0 = the stack's top

    bool isValid() const { return !id.isEmpty(); }
    bool operator==(const StackRef &o) const { return id == o.id && pos == o.pos; }
    bool operator!=(const StackRef &o) const { return !(*this == o); }

    /* "<id>:<pos>", or "" for no stack. */
    QString toString() const;
    /* Anything malformed reads as no stack. */
    static StackRef fromString(const QString &s);
    /* A new random id. */
    static QString newId();
};

namespace Stacks {

/*  Write ref to src's sidecar (creating it if need be); an invalid ref removes the
    attribute. Returns false, having logged why, when the sidecar cannot be written
    (read-only folder, symlink, a version key). Nothing changes when the sidecar already
    says the same. */
bool write(const QString &src, const StackRef &ref);

/*  What src's sidecar says, read now. */
StackRef read(const QString &src);

} // namespace Stacks

#endif // STACKS_H
