#include "blacksite/core/unique_fd.hpp"

#include <cerrno>
#include <fcntl.h>
#include <gtest/gtest.h>
#include <unistd.h>
#include <utility>

using blacksite::core::UniqueFd;

TEST(UniqueFdTest, MoveAndResetCloseEachOwnedDescriptor)
{
    UniqueFd source{::open("/dev/null", O_RDONLY | O_CLOEXEC)};
    UniqueFd destination{::open("/dev/null", O_RDONLY | O_CLOEXEC)};
    ASSERT_TRUE(source);
    ASSERT_TRUE(destination);
    const int original_source = source.get();
    const int original_destination = destination.get();
    destination = std::move(source);
    EXPECT_FALSE(source);
    EXPECT_EQ(destination.get(), original_source);
    EXPECT_EQ(::fcntl(original_destination, F_GETFD), -1);
    EXPECT_EQ(errno, EBADF);

    destination.reset(original_source);
    EXPECT_GE(::fcntl(original_source, F_GETFD), 0);
    errno = EINTR;
    destination.reset();
    EXPECT_EQ(errno, EINTR);
    EXPECT_EQ(::fcntl(original_source, F_GETFD), -1);
    EXPECT_EQ(errno, EBADF);
}

TEST(UniqueFdTest, ReleaseTransfersResponsibilityToCaller)
{
    UniqueFd descriptor{::open("/dev/null", O_RDONLY | O_CLOEXEC)};
    ASSERT_TRUE(descriptor);
    UniqueFd moved{std::move(descriptor)};
    EXPECT_FALSE(descriptor);
    const int raw = moved.release();
    EXPECT_FALSE(moved);
    EXPECT_GE(::fcntl(raw, F_GETFD), 0);
    EXPECT_EQ(::close(raw), 0);
}

TEST(UniqueFdTest, DestructionClosesAnOwnedDescriptor)
{
    int raw = -1;
    {
        UniqueFd descriptor{::open("/dev/null", O_RDONLY | O_CLOEXEC)};
        ASSERT_TRUE(descriptor);
        raw = descriptor.get();
    }
    EXPECT_EQ(::fcntl(raw, F_GETFD), -1);
    EXPECT_EQ(errno, EBADF);
}
