// The lists of engine/storm/stpl.h: an element in several of them at once, whose links lie behind other members.
#include <initializer_list>
#include <vector>
#include "engine/storm/stpl.h"
#include "tools/ext-tables-test/Checks.h"

/// The link of its base lies behind the place of its virtual functions.
struct Element : public TSLinkedNode<Element> {
    int number = 0;
    TSLink<Element> m_byKind;
    char between[24] = {};
    TSLink<Element> m_byAge;

    Element() = default;
    virtual ~Element() = default;

    virtual int Number() const {
        return this->number;
    }
};

struct Named : public TSHashObject<Named, HASHKEY_STRI> {
    int number = 0;
};

/** The numbers of a list from its head on, then the same from its tail back: both ways have to agree. */
template <class TList>
static bool Holds(TList& list, std::initializer_list<int> numbers) {
    std::vector<int> onwards;
    std::vector<int> back;

    for (Element* element = list.Head(); element; element = list.Next(element)) {
        onwards.push_back(element->Number());
    }

    for (Element* element = list.Tail(); element; element = list.Prev(element)) {
        back.insert(back.begin(), element->Number());
    }

    return onwards == std::vector<int>(numbers) && back == onwards && (list.Head() == nullptr) == (list.IsEmpty() != 0);
}

void ListsCases() {
    Case("lists: an element in three of them, put in, taken out and walked both ways");
    Element elements[4];

    for (int i = 0; i < 4; i++) {
        elements[i].number = i + 1;
    }

    TSList<Element> own;
    TSExplicitList<Element, &Element::m_byKind> byKind;
    TSExplicitList<Element> byAge;
    byAge.SetLink(&Element::m_byAge);
    CHECK(Holds(own, {}) && Holds(byKind, {}) && Holds(byAge, {}));

    for (Element& element : elements) {
        own.LinkToTail(&element);
        byKind.LinkToHead(&element);
        byAge.LinkToTail(&element);
    }

    CHECK(own.Link(&elements[1]) == &elements[1].m_link && byKind.Link(&elements[1]) == &elements[1].m_byKind && byAge.Link(&elements[1]) == &elements[1].m_byAge);
    CHECK(Holds(own, { 1, 2, 3, 4 }) && Holds(byKind, { 4, 3, 2, 1 }) && Holds(byAge, { 1, 2, 3, 4 }));

    // Out by the list and by the link alone: from the middle, the tail and the head. The other lists keep theirs.
    byAge.UnlinkNode(&elements[1]);
    elements[3].m_byAge.Unlink();
    CHECK(Holds(byAge, { 1, 3 }) && !byAge.IsLinked(&elements[1]) && !elements[3].m_byAge.IsLinked());
    elements[0].m_byKind.Unlink();
    elements[3].m_byKind.Unlink();
    CHECK(Holds(byKind, { 3, 2 }) && Holds(own, { 1, 2, 3, 4 }));

    byAge.LinkNode(&elements[1], TSLIST_LINK_AFTER, &elements[0]);
    byAge.LinkNode(&elements[3], TSLIST_LINK_BEFORE, &elements[0]);
    CHECK(Holds(byAge, { 4, 1, 2, 3 }));

    // One list goes into another, at its head.
    TSList<Element> other;
    other.LinkToTail(&elements[2]);
    other.LinkToTail(&elements[0]);
    CHECK(Holds(own, { 2, 4 }) && Holds(other, { 3, 1 }));
    own.Combine(&other, TSLIST_LINK_AFTER, nullptr);
    CHECK(Holds(own, { 3, 1, 2, 4 }) && Holds(other, {}));

    // An element that goes leaves its lists.
    {
        Element gone;
        gone.number = 9;
        own.LinkToHead(&gone);
        byKind.LinkToTail(&gone);
        CHECK(Holds(own, { 9, 3, 1, 2, 4 }) && Holds(byKind, { 3, 2, 9 }));
    }

    CHECK(Holds(own, { 3, 1, 2, 4 }) && Holds(byKind, { 3, 2 }));
    own.UnlinkAll();
    byKind.UnlinkAll();
    byAge.UnlinkAll();
    CHECK(Holds(own, {}) && Holds(byKind, {}) && Holds(byAge, {}));

    Case("lists: a table by name, grown well past its first size");
    TSHashTable<Named, HASHKEY_STRI> table;
    char name[16];

    for (int i = 0; i < 500; i++) {
        SStrPrintf(name, sizeof(name), "Name%d", i);
        table.New(name, 0, 0)->number = i;
    }

    int right = 0;

    for (int i = 0; i < 500; i += 2) {
        SStrPrintf(name, sizeof(name), "nAME%d", i);
        table.Delete(table.Ptr(name));
    }

    for (int i = 0; i < 500; i++) {
        SStrPrintf(name, sizeof(name), "NAME%d", i);
        Named* found = table.Ptr(name);
        right += i % 2 ? found && found->number == i : !found;
    }

    int count = 0;

    for (Named* named = table.Head(); named; named = table.Next(named)) {
        count++;
    }

    CHECK(right == 500 && count == 250);
}
