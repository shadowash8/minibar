//-------------------------------------------------------------------------------------------------
// Copyright (c) 2026 Marcus Geelnard
//
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
// associated documentation files (the "Software"), to deal in the Software without restriction,
// including without limitation the rights to use, copy, modify, merge, publish, distribute,
// sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all copies or
// substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT
// NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
// DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//-------------------------------------------------------------------------------------------------

#ifndef MINIBAR_DIALOG_FACTORY_H_
#define MINIBAR_DIALOG_FACTORY_H_

enum dialog_kind_t {
  DIALOG_KIND_OK_CANCEL = 0,  // A question with "OK" and "Cancel" buttons.
  DIALOG_KIND_ABOUT = 1,      // The "About" dialog (the question and the callback are not used).
};

enum dialog_response_t {
  DIALOG_RESPONSE_OK = 0,
  DIALOG_RESPONSE_CANCEL = 1,
};

typedef void (*dialog_callback_t)(void* user_data, enum dialog_response_t response);

typedef struct dialog_factory_s {
  void (*open)(struct dialog_factory_s* factory,
               enum dialog_kind_t kind,
               const char* question,
               dialog_callback_t callback,
               void* user_data);
  void* context;
} dialog_factory_t;

#endif  // MINIBAR_DIALOG_FACTORY_H_
