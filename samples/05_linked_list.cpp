// A singly linked list built with new and taken down with delete.
// Exercises: heap objects, arrows between them, a null tail, and a
// dangling pointer after the list is freed.
#include <cstdio>

struct Node {
    int value;
    Node *next;
};

Node *push_front(Node *head, int value) {
    Node *fresh = new Node;
    fresh->value = value;
    fresh->next = head;
    return fresh;
}

int length_of(const Node *head) {
    int count = 0;
    for (const Node *p = head; p != nullptr; p = p->next)
        ++count;
    return count;
}

void free_list(Node *head) {
    while (head != nullptr) {
        Node *doomed = head;
        head = head->next;
        delete doomed;
    }
}

int main() {
    Node *head = nullptr;
    head = push_front(head, 3);
    head = push_front(head, 2);
    head = push_front(head, 1);

    int n = length_of(head);

    int total = 0;
    for (Node *p = head; p != nullptr; p = p->next)
        total += p->value;

    free_list(head);
    // head still holds the old address, but that memory is gone.
    head = nullptr;

    printf("length=%d total=%d\n", n, total);
    return 0;
}
