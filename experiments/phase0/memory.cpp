#include <iostream>
#include <memory>
#include <utility>

int main()
{
    const int local = 7;
    auto owner = std::make_unique<int>(11);
    auto moved_owner = std::move(owner);
    std::cout << "Local object: " << static_cast<const void*>(&local)
              << ", value " << local << '\n'
              << "Dynamic object: " << static_cast<const void*>(moved_owner.get())
              << ", value " << *moved_owner << '\n'
              << "Moved-from owner is empty: " << std::boolalpha << !owner << '\n';
}
