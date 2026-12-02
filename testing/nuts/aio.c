/****************************************************************************
 * apps/testing/nuts/aio.c
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Licensed to the Apache Software Foundation (ASF) under one or more
 * contributor license agreements.  See the NOTICE file distributed with
 * this work for additional information regarding copyright ownership.  The
 * ASF licenses this file to you under the Apache License, Version 2.0 (the
 * "License"); you may not use this file except in compliance with the
 * License.  You may obtain a copy of the License at
 *
 *   http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
 * WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.  See the
 * License for the specific language governing permissions and limitations
 * under the License.
 *
 ****************************************************************************/

/****************************************************************************
 * Included Files
 ****************************************************************************/

#include <aio.h>
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "nuts.h"

/****************************************************************************
 * Pre-processor Definitions
 ****************************************************************************/

#define AIO_WRITE_OFFSET 7
#define AIO_TIMEOUT_SEC  5

/****************************************************************************
 * Private Data
 ****************************************************************************/

static const char g_payload[] = "NUTS asynchronous write";

/****************************************************************************
 * Private Functions
 ****************************************************************************/

static int wait_for_completion(FAR const struct aiocb *request,
                               FAR const sigset_t *signals)
{
  const struct timespec timeout =
  {
    .tv_sec = AIO_TIMEOUT_SEC
  };

  siginfo_t info;
  int ret;

  ret = sigtimedwait(signals, &info, &timeout);
  if (ret < 0)
    {
      return -errno;
    }

  /* The result is available before NuttX queues the completion signal. */

  if (info.si_value.sival_ptr != request ||
      aio_error(request) == EINPROGRESS)
    {
      return -EIO;
    }

  return 0;
}

static ssize_t write_async(int fd)
{
  FAR struct aiocb *request;
  sigset_t signals;
  sigset_t previous;
  ssize_t result;
  int ret;

  request = calloc(1, sizeof(*request));
  if (request == NULL)
    {
      return -ENOMEM;
    }

  /* NuttX sends SIGPOLL when the request completes, even for SIGEV_NONE. */

  sigemptyset(&signals);
  sigaddset(&signals, SIGPOLL);
  if (sigprocmask(SIG_BLOCK, &signals, &previous) < 0)
    {
      result = -errno;
      free(request);
      return result;
    }

  request->aio_fildes = fd;
  request->aio_offset = AIO_WRITE_OFFSET;
  request->aio_buf = (FAR void *)g_payload;
  request->aio_nbytes = sizeof(g_payload);
  request->aio_sigevent.sigev_notify = SIGEV_NONE;

  if (aio_write(request) < 0)
    {
      result = -errno;
    }
  else
    {
      result = wait_for_completion(request, &signals);
      if (result == 0)
        {
          result = aio_return(request);
          if (result < 0)
            {
              result = -errno;
            }
        }
      else
        {
          ret = aio_cancel(fd, request);
          if (wait_for_completion(request, &signals) == 0 ||
              ret == AIO_CANCELED)
            {
              aio_return(request);
            }
          else
            {
              /* A stuck worker may still reference the control block. */

              request = NULL;
            }
        }
    }

  sigprocmask(SIG_SETMASK, &previous, NULL);
  free(request);
  return result;
}

static void aio_write_readback(FAR void **state)
{
  char path[] = CONFIG_LIBC_TMPDIR "/nuts-aio-XXXXXX";
  char readback[sizeof(g_payload)];
  ssize_t written = -1;
  ssize_t nread = -1;
  int fd;
  int removed;
  int closed;

  UNUSED(state);

  fd = mkstemp(path);
  assert_true(fd >= 0);

  /* Unlink while the descriptor is open so failures leave no file behind. */

  removed = unlink(path);
  if (removed == 0)
    {
      written = write_async(fd);
      if (written == sizeof(g_payload))
        {
          nread = pread(fd, readback, sizeof(readback), AIO_WRITE_OFFSET);
        }
    }

  closed = close(fd);
  assert_int_equal(removed, 0);
  assert_int_equal(closed, 0);
  assert_int_equal(written, sizeof(g_payload));
  assert_int_equal(nread, sizeof(readback));
  assert_memory_equal(readback, g_payload, sizeof(readback));
}

/****************************************************************************
 * Public Functions
 ****************************************************************************/

int nuts_aio(void)
{
  const struct CMUnitTest tests[] =
  {
    cmocka_unit_test(aio_write_readback),
  };

  return cmocka_run_group_tests_name("aio", tests, NULL, NULL);
}
