/* SPDX-License-Identifier: MIT */
#ifndef _WEBUI_H_
#define _WEBUI_H_

void webui_init(void);

/* 主循环调用：处理 TCP 连接与数据（非阻塞，10 槽连接池） */
void webui_poll(void);

#endif /* _WEBUI_H_ */
