/**
 * Cấu hình Node-RED cho Hộp theo dõi sức khỏe (Nhóm 24).
 * Chạy bằng: npm start   (trong thư mục nodered/)
 *
 * Các thông tin bí mật (MongoDB, Telegram, Gmail) đặt trong file .env
 * (sao chép từ .env.example) — KHÔNG đưa vào flows.json.
 */
const path = require('path')
require('dotenv').config({ path: path.join(__dirname, '.env') })

module.exports = {
    flowFile: 'flows.json',
    flowFilePretty: true,

    // Không có thông tin đăng nhập nào lưu trong flow, nên để Node-RED tự sinh khóa
    credentialSecret: process.env.NODE_RED_CREDENTIAL_SECRET || false,

    uiPort: Number(process.env.PORT) || 1880,

    // default  : lưu trong RAM (dùng cho MongoClient, biến tạm)
    // file     : lưu xuống ổ đĩa (trạng thái LED, cài đặt Telegram/email) để giữ khi khởi động lại
    contextStorage: {
        default: { module: 'memory' },
        file: { module: 'localfilesystem' }
    },

    // Cho phép function node dùng thư viện npm (mongodb, nodemailer)
    functionExternalModules: true,
    functionTimeout: 0,

    logging: {
        console: { level: 'info', metrics: false, audit: false }
    },

    exportGlobalContextKeys: false,

    editorTheme: {
        projects: { enabled: false },
        tours: false
    }
}
