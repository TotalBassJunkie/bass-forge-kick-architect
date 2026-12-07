// B-76: Verwaltung der nutzereigenen Styles eines Ordners.
#include "library/UserStyles.h"

#include <algorithm>
#include <utility>

namespace bfka
{

namespace
{
    /** Sortierung nach Name, dann id (N11: gilt nach scan() und addOrReplace()). */
    void sortByName (std::vector<UserStyle>& styles)
    {
        std::stable_sort (styles.begin(), styles.end(),
                          [] (const UserStyle& a, const UserStyle& b)
                          {
                              const auto byName = a.name.compareIgnoreCase (b.name);

                              if (byName != 0)
                                  return byName < 0;

                              return a.id.compareIgnoreCase (b.id) < 0;
                          });
    }
} // namespace

juce::File UserStyles::defaultDirectory()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
               .getChildFile ("BassForge")
               .getChildFile ("KickArchitect")
               .getChildFile ("Styles");
}

UserStyles::UserStyles (const juce::File& directory)
    : dir (directory == juce::File {} ? defaultDirectory() : directory)
{
}

int UserStyles::scan()
{
    items.clear();

    if (dir.createDirectory().failed())
        return 0;

    juce::Array<juce::File> found;
    dir.findChildFiles (found, juce::File::findFiles, false, StyleIO::fileWildcard());

    for (const auto& file : found)
    {
        juce::String error;
        auto style = StyleIO::load (file, error);

        // Ungueltige Dateien werden uebersprungen, nicht als Fehler gemeldet.
        // N11: doppelte ids (zwei Dateien, gleiche id) nur einmal aufnehmen.
        if (style.has_value() && find (style->id) == nullptr)
            items.push_back (std::move (*style));
    }

    sortByName (items);

    return (int) items.size();
}

bool UserStyles::addOrReplace (const UserStyle& style, juce::String& error)
{
    if (! style.isValid())
    {
        error = "Style braucht eine id (nur A-Z, a-z, 0-9, _ und -) und einen Namen.";
        return false;
    }

    const auto file = dir.getChildFile (style.id + "." + StyleIO::fileExtension());

    if (! StyleIO::save (file, style, error))
        return false;

    for (auto& item : items)
    {
        if (item.id == style.id)
        {
            item = style;
            sortByName (items);   // Name kann sich geaendert haben (N11)
            return true;
        }
    }

    items.push_back (style);
    sortByName (items);
    return true;
}

bool UserStyles::remove (const juce::String& id, juce::String& error)
{
    const auto it = std::find_if (items.begin(), items.end(),
                                  [&id] (const UserStyle& s) { return s.id == id; });

    if (it == items.end())
    {
        error = "Style nicht gefunden.";
        return false;
    }

    // M23: nie ausserhalb des Style-Ordners loeschen.
    if (! UserStyle::isSafeId (id))
    {
        error = "Ungueltige Style-id.";
        return false;
    }

    const auto file = dir.getChildFile (id + "." + StyleIO::fileExtension());

    if (file.existsAsFile() && ! file.deleteFile())
    {
        error = "Datei konnte nicht geloescht werden: " + file.getFullPathName();
        return false;
    }

    items.erase (it);
    return true;
}

const UserStyle* UserStyles::find (const juce::String& id) const noexcept
{
    for (const auto& item : items)
    {
        if (item.id == id)
            return &item;
    }

    return nullptr;
}

} // namespace bfka
