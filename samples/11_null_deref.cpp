// CRASHES ON PURPOSE: reads through a null pointer.
// Expected: a red banner saying null pointer, pointing at the line
// marked below. The search returns null when the key is absent and the
// caller forgets to check -- the most common way a null deref happens.
#include <cstdio>

struct Node {
    int value;
    Node *next;
};

Node *find_value(Node *head, int wanted) {
    for (Node *p = head; p != nullptr; p = p->next)
        if (p->value == wanted)
            return p;
    return nullptr;  // not found
}

int main() {
    Node *third = new Node{3, nullptr};
    Node *second = new Node{2, third};
    Node *first = new Node{1, second};

    Node *found = find_value(first, 2);
    printf("found %d\n", found->value);

    Node *missing = find_value(first, 99);
    // Bug: missing is null here, and nothing checks it.
    printf("missing %d\n", missing->value);

    return 0;
}
